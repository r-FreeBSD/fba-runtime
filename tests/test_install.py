"""Repeat real FreeBSD staging as an ordinary user against a simulated host prefix."""
import hashlib
import os
from pathlib import Path
import platform
import pwd
import shlex
import shutil
import stat
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parent.parent


@unittest.skipUnless(platform.system() == 'FreeBSD', 'requires native FreeBSD install/ln/make')
class InstallTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory(prefix='fba-install-')
        self.addCleanup(self.temp.cleanup)
        self.work = Path(self.temp.name)
        self.source = self.work / 'source'
        shutil.copytree(ROOT, self.source,
                        ignore=shutil.ignore_patterns('.git', 'target', 'dist', 'build', '__pycache__', '.zig-cache'))
        self.assertTrue((self.source / 'fba').is_file(), 'build the native runtime before testing installation')
        (self.source / 'fba').touch()
        self.prefix = self.work / 'host-prefix'
        self.shared = self.prefix / 'share/appjail'
        self.shared.mkdir(parents=True)
        self.canary = self.shared / 'host-canary'
        self.canary.write_bytes(b'Existing AppJail data must remain unchanged.\n')
        self.canary.chmod(0o444)
        (self.prefix / 'bin').mkdir()
        (self.prefix / 'bin/appjail').write_text('#!/bin/sh\nexit 0\n')
        (self.prefix / 'bin/appjail').chmod(0o555)
        self.stage = self.work / 'stage'
        self.uid = pwd.getpwnam('nobody').pw_uid if os.geteuid() == 0 else os.getuid()
        self.user = pwd.getpwuid(self.uid)
        if os.geteuid() == 0:
            for path in [self.work, *self.work.rglob('*')]:
                os.chown(path, self.uid, self.user.pw_gid, follow_symlinks=False)
        self.config = self.stage / str(self.prefix).lstrip('/') / 'libexec/fba-appjail/etc/appjail/appjail.conf'
        self.expected = (self.source / 'packaging/appjail/appjail.conf').read_text().replace('@PREFIX@', str(self.prefix))
        self.host_before = self.snapshot()

    def snapshot(self):
        result = {}
        for path in [self.prefix, *sorted(self.prefix.rglob('*'))]:
            info = path.lstat()
            value = os.readlink(path) if path.is_symlink() else (
                hashlib.sha256(path.read_bytes()).hexdigest() if path.is_file() else None)
            result[str(path.relative_to(self.prefix))] = (info.st_mode, info.st_uid, info.st_gid,
                                                        info.st_mtime_ns, value)
        return result

    def install(self, success=True):
        command = ['make', 'install', 'DESTDIR=' + str(self.stage), 'PREFIX=' + str(self.prefix)]
        if os.geteuid() == 0:
            command = ['su', '-m', self.user.pw_name, '-c', shlex.join(command)]
        result = subprocess.run(command, cwd=self.source, capture_output=True, text=True, timeout=60)
        self.assertEqual(result.returncode == 0, success, result.stdout + result.stderr)
        self.assertEqual(self.snapshot(), self.host_before, 'installation wrote outside DESTDIR')
        self.assertEqual(list(self.config.parent.glob('appjail.conf.*')), [], 'rendered temporary config leaked')
        if success:
            self.assertFalse(self.config.is_symlink())
            self.assertEqual(self.config.read_text(), self.expected)
            self.assertEqual(stat.S_IMODE(self.config.stat().st_mode), 0o444)
            self.assertEqual(self.config.stat().st_uid, self.uid)
            private = self.config.parents[2]
            for relative, target in [('bin/appjail', self.prefix / 'bin/appjail'),
                                     ('share/appjail', self.shared)]:
                link = private / relative
                self.assertTrue(link.is_symlink())
                self.assertEqual(os.readlink(link), str(target))

    def test_repeated_ordinary_stage_replaces_readonly_config_without_host_writes(self):
        self.install()
        old_inode = self.config.stat().st_ino
        self.install()
        self.assertNotEqual(self.config.stat().st_ino, old_inode, 'configuration was not safely replaced')
        self.install()

    def test_config_symlink_cannot_redirect_installation_outside_stage(self):
        self.install()
        self.config.unlink()
        self.config.symlink_to(self.canary)
        self.install()
        self.config.unlink()
        self.config.symlink_to(self.shared, target_is_directory=True)
        self.install(success=False)
        self.assertTrue(self.config.is_symlink())
        self.assertEqual(os.readlink(self.config), str(self.shared))


if __name__ == '__main__':
    unittest.main(verbosity=2)
