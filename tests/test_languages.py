"""Native source-to-FBA samples; never provision or reload host firewall policy."""
import io
import json
import os
from pathlib import Path
import platform
import pwd
import re
import shlex
import shutil
import socket
import subprocess
import tarfile
import tempfile
import unittest

import test_runtime

ROOT = Path(__file__).resolve().parent.parent
FBA = Path('/usr/local/bin/fba')
ENABLED = (platform.system() == 'FreeBSD' and os.geteuid() == 0
           and os.environ.get('FBA_TEST_PRIVILEGED') == '1'
           and os.environ.get('FBA_TEST_LANGUAGES') == '1')


@unittest.skipUnless(ENABLED, 'requires installed runtime and opt-in disposable FreeBSD VM')
class LanguageTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        if os.environ.get('FBA_TEST_LANGUAGE_NETWORK') == '1':
            if (not Path('/dev/pf').exists() or not subprocess.check_output(
                    ['pfctl', '-s', 'info'], text=True).startswith('Status: Enabled')):
                raise RuntimeError('network fixture requires enabled PF before starting the tracked SSH session')
        cls.canary = Path('/tmp/fba-language-host-canary')
        if cls.canary.exists() or cls.canary.is_symlink():
            raise RuntimeError('refusing an existing language host canary')
        cls.canary.write_bytes(b'private host fixture\n')
        cls.addClassCleanup(cls.canary.unlink)

    def cli(self, *args, success=True):
        result = subprocess.run([str(FBA), *map(str, args)], capture_output=True, text=True,
                                timeout=60, env=dict(os.environ, FBA_NETWORK='internet'))
        self.assertEqual(result.returncode == 0, success, result.stdout + result.stderr)
        return result

    def check_sample(self, suffix, language):
        account = pwd.getpwnam('nobody')
        self.id = f'org.r-freebsd.LanguageTest{os.getpid()}{suffix.replace("-", "")}'
        app = Path('/var/db/fba/apps') / self.id
        state = Path('/var/db/fba/data') / str(account.pw_uid) / self.id
        self.assertFalse(app.exists()); self.assertFalse(state.exists())
        def cleanup():
            test_runtime.RuntimeTests.clean_app(self, app)
            if state.exists(): shutil.rmtree(state)
        self.addCleanup(cleanup)
        with tempfile.TemporaryDirectory(prefix='fba-language-') as folder:
            work = Path(folder)
            source = work / ('hello-' + suffix)
            shutil.copytree(ROOT / 'examples' / ('hello-' + suffix), source,
                            ignore=shutil.ignore_patterns('build', 'dist', '.zig-cache', '__pycache__'))
            shutil.copytree(ROOT / 'examples/languages', work / 'languages')
            (work / 'home').mkdir()
            for path in [work, *work.rglob('*')]:
                os.chown(path, account.pw_uid, account.pw_gid)
            recipe = source / 'fba.json'
            settings = json.loads(recipe.read_text())
            self.assertEqual(settings['app']['permissions'], {'network': False, 'filesystem': [], 'devices': []})
            build = ['env', 'HOME=' + str(work / 'home'), 'FBA=' + str(FBA), str(FBA), 'build', str(recipe)]
            if suffix == 'java':
                build.insert(1, 'LD_LIBRARY_PATH=/usr/local/openjdk21/lib/server:/usr/local/openjdk21/lib')
            result = subprocess.run(['su', '-m', account.pw_name, '-c', shlex.join(build)],
                                    capture_output=True, text=True, timeout=300)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            original = source / 'dist' / (settings['app']['id'] + '.fba')
            self.assertIn('Network permission: no', self.cli('info', original).stdout)
            with tarfile.open(original) as archive:
                names = archive.getnames()
                self.assertIn('licenses/FreeBSD-COPYRIGHT', names)
                if suffix == 'java':
                    self.assertIn('usr/local/openjdk21/lib/modules', names)
                    self.assertIn('app/Hello.class', names)
                    self.assertTrue(any(name.startswith('usr/local/openjdk21/legal/') for name in names))
                if suffix == 'go': self.assertIn('licenses/Go-LICENSE', names)
                if suffix == 'zig': self.assertIn('licenses/Zig-LICENSE', names)
                if suffix == 'objective-c': self.assertTrue(any('licenses/native/libobjc2-' in name for name in names))
            def bundle(version, network):
                target = work / 'variant.fba'
                with tarfile.open(original) as source_archive, tarfile.open(target, 'w') as output:
                    for member in source_archive:
                        data = source_archive.extractfile(member) if member.isfile() else None
                        if member.name == 'manifest.json':
                            manifest = json.load(data)
                            manifest.update(id=self.id, version=str(version))
                            manifest['permissions']['network'] = network
                            content = json.dumps(manifest).encode()
                            member.size = len(content)
                            data = io.BytesIO(content)
                        output.addfile(member, data)
                        if data: data.close()
                return target
            commands = [['mount', '-p'], ['jls', '-n'], ['ifconfig', '-l'],
                        ['sysctl', '-n', 'net.inet.ip.forwarding'], ['devfs', 'rule', 'showsets']]
            pf = Path('/dev/pf').exists()
            if pf:
                commands += [['pfctl', '-sr'], ['pfctl', '-sn'], ['pfctl', '-t', 'fba_test_canary', '-Ts']]
            before = [subprocess.check_output(command) for command in commands]
            disk_policy = Path('/etc/pf.conf').read_bytes() if Path('/etc/pf.conf').exists() else None
            remote = os.environ.get('SSH_CONNECTION', '').split()
            def ssh_states():
                if not pf or len(remote) != 4: return []
                ids, selected = [], False
                for line in subprocess.check_output(['pfctl', '-ss', '-vv'], text=True).splitlines():
                    if line and not line[0].isspace(): selected = remote[0] + ':' + remote[1] in line
                    match = re.search(r'id: ([0-9a-f]+)', line)
                    if selected and match: ids.append(match.group(1))
                return ids
            states = ssh_states()
            if pf: self.assertTrue(states, 'use a tracked SSH connection for the PF fixture')
            self.cli('install', '--allow-unsigned', bundle(1, False))
            def launch(network, tcp, count):
                output = self.cli('run', '--user', account.pw_name, self.id).stdout.strip()
                expected = (f'language={language} uid={account.pw_uid} jailed=1 network={network} '
                            f'tcp={tcp} private=denied counter={count}')
                self.assertEqual(output, expected)
                self.assertEqual((state / 'counter').read_text().strip(), str(count))
                self.assertEqual(state.stat().st_uid, account.pw_uid)
                self.assertEqual(before, [subprocess.check_output(command) for command in commands])
                self.assertEqual(states, ssh_states())
                self.assertEqual(disk_policy, Path('/etc/pf.conf').read_bytes() if Path('/etc/pf.conf').exists() else None)
                if network == 'internet':
                    anchor = 'fba/fba_' + self.id.removeprefix('org.r-freebsd.')
                    for selector in ('-sr', '-sn', '-sTables'):
                        self.assertEqual(subprocess.check_output(['pfctl', '-a', anchor, selector]), b'')
                    self.assertNotIn('10.253.0.2:', subprocess.check_output(['pfctl', '-ss'], text=True))
                print(output, flush=True)
            launch('none', 0, 1)
            launch('none', 0, 2)
            self.cli('update', '--allow-unsigned', bundle(2, True))
            count = 2
            if os.environ.get('FBA_TEST_LANGUAGE_NETWORK') == '1':
                self.assertTrue(pf)
                try:
                    connection = socket.create_connection(('1.1.1.1', 443), timeout=2)
                    connection.close(); expected_tcp = 1
                except OSError: expected_tcp = 0
                launch('internet', expected_tcp, 3)
                count = 3
            elif not pf:
                self.assertIn('administrator-installed', self.cli('run', '--user', account.pw_name, self.id, success=False).stderr)
            self.cli('update', '--allow-unsigned', bundle(3, False))
            launch('none', 0, count + 1)
            self.cli('rollback', self.id)
            if os.environ.get('FBA_TEST_LANGUAGE_NETWORK') == '1':
                launch('internet', expected_tcp, count + 2)
            elif not pf:
                self.assertIn('administrator-installed', self.cli('run', '--user', account.pw_name, self.id, success=False).stderr)
            self.cli('uninstall', self.id)
            self.assertTrue((state / 'counter').exists(), 'uninstall must retain app data')
            self.assertFalse(app.exists())
            self.assertEqual(before, [subprocess.check_output(command) for command in commands])

    def test_zig(self): self.check_sample('zig', 'Zig')
    def test_go(self): self.check_sample('go', 'Go')
    def test_java(self): self.check_sample('java', 'Java')
    def test_objective_c(self): self.check_sample('objective-c', 'Objective-C')


if __name__ == '__main__':
    unittest.main(verbosity=2)
