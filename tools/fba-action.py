#!/usr/bin/env python3
"""GitHub Action staging and native VM build; never launch an app or provision PF."""
import hashlib
import json
import os
from pathlib import Path, PurePosixPath
import platform
import pwd
import re
import shlex
import shutil
import subprocess
import sys

SDK = Path(__file__).resolve().parent.parent
STAGED = '.fba-action-sdk'
OUTPUT = 'fba-artifacts'


def inputs(workspace, recipe, packages, library_path):
    relative = PurePosixPath(recipe)
    if (not recipe or relative.is_absolute() or '..' in relative.parts or '\\' in recipe
            or any(ord(c) < 32 for c in recipe)):
        raise ValueError('recipe must be a relative file inside the application checkout')
    resolved = (workspace / recipe).resolve(strict=True)
    if not resolved.is_file() or not resolved.is_relative_to(workspace.resolve()):
        raise ValueError('recipe must stay inside the application checkout')
    names = packages.split()
    if any(not re.fullmatch(r'[A-Za-z0-9][A-Za-z0-9_.+\-]*', name) for name in names):
        raise ValueError('packages must contain package names, not options, paths, URLs or shell commands')
    for directory in library_path.split(':') if library_path else []:
        path = PurePosixPath(directory)
        if (not directory.startswith(('/usr/local/', '/usr/lib/', '/lib/')) or '..' in path.parts
                or any(ord(c) < 32 for c in directory)):
            raise ValueError('build-library-path requires absolute FreeBSD runtime library directories')
    return {'recipe': recipe, 'packages': names, 'library_path': library_path}


def stage(workspace):
    config = inputs(workspace, os.environ.get('FBA_INPUT_RECIPE', 'fba.json'),
                    os.environ.get('FBA_INPUT_PACKAGES', ''), os.environ.get('FBA_INPUT_LIBRARY_PATH', ''))
    for name in (STAGED, OUTPUT):
        path = workspace / name
        if path.exists() or path.is_symlink():
            raise ValueError(f'{name} already exists; use one packaging invocation in a clean job')
    config['source_commit'] = None
    if shutil.which('git'):
        commit = subprocess.run(['git', '-C', str(workspace), 'rev-parse', 'HEAD'],
                                capture_output=True, text=True)
        if commit.returncode == 0:
            config['source_commit'] = commit.stdout.strip()
    config['sdk_ref'] = os.environ.get('FBA_SDK_REF') or 'local checkout'
    shutil.copytree(SDK, workspace / STAGED, ignore=shutil.ignore_patterns(
        '.git', STAGED, OUTPUT, 'target', 'dist', 'build', '__pycache__', '.zig-cache', 'fba', 'fba-xdg-documents'))
    (workspace / STAGED / 'action-config.json').write_text(json.dumps(config))
    (workspace / OUTPUT).mkdir()


def build(workspace, config):
    if os.geteuid() == 0:
        raise ValueError('compile application source as an ordinary user')
    bundle = workspace / OUTPUT / 'application.fba'
    subprocess.run(['/usr/local/bin/fba', 'build', str(workspace / config['recipe']),
                    '--output', str(bundle)], check=True)
    with bundle.open('rb') as stream:
        digest = hashlib.file_digest(stream, 'sha256').hexdigest()
    bundle.with_suffix('.fba.sha256').write_text(digest + '  application.fba\n')
    info = subprocess.check_output(['/usr/local/bin/fba', 'info', str(bundle)], text=True)
    recipe = json.loads((workspace / config['recipe']).read_text())
    report = {'source_commit': config.get('source_commit'), 'sdk_ref': config.get('sdk_ref'),
              'release': platform.release(), 'architecture': platform.machine(), 'build_uid': os.getuid(),
              'recipe': config['recipe'], 'permissions': recipe['app']['permissions'], 'sha256': digest,
              'requested_packages': config['packages'], 'bundle_info': info,
              'sdk_source_sha256': {name: hashlib.sha256((SDK / name).read_bytes()).hexdigest()
                                    for name in ('src/fba.c', 'src/access.h', 'src/user-network.h', 'src/backend.h', 'tools/fba-build.py')}}
    (workspace / OUTPUT / 'build-info.json').write_text(json.dumps(report, indent=2) + '\n')
    print(info, end='')
    print('Unsigned bundle:', bundle)


def vm(workspace, config):
    if platform.system() != 'FreeBSD' or platform.machine() != 'amd64' or os.geteuid() != 0:
        raise ValueError('VM setup requires root in a disposable FreeBSD amd64 build VM')
    subprocess.run(['pkg', 'install', '-y', 'libucl', 'libslirp', 'python3', 'pkgconf', 'fusefs-libs3', *config['packages']], check=True)
    try:
        pwd.getpwnam('fbabuild')
    except KeyError:
        subprocess.run(['pw', 'useradd', 'fbabuild', '-m', '-s', '/bin/sh'], check=True)
    else:
        raise ValueError('refusing to adopt an existing fbabuild account')
    subprocess.run(['chown', '-R', '-P', 'fbabuild:fbabuild', str(workspace)], check=True)
    environment = {'HOME': '/home/fbabuild', 'USER': 'fbabuild', 'LOGNAME': 'fbabuild',
                   'PATH': '/usr/local/bin:/usr/bin:/bin:/usr/sbin:/sbin', 'LANG': 'C.UTF-8',
                   'GITHUB_WORKSPACE': str(workspace)}
    compile_sdk = ['make', '-C', str(SDK), 'all', 'CFLAGS=-O2 -Wall -Wextra -Wpedantic -Werror']
    subprocess.run(['su', '-m', 'fbabuild', '-c', shlex.join(compile_sdk)], env=environment, check=True)
    subprocess.run(['make', '-C', str(SDK), 'install'], check=True)
    command = ['/usr/local/bin/python3', str(SDK / 'tools/fba-action.py'), 'build']
    if config['library_path']:
        command = ['env', 'LD_LIBRARY_PATH=' + config['library_path'], *command]
    subprocess.run(['su', '-m', 'fbabuild', '-c', shlex.join(command)], env=environment, check=True)


def main():
    workspace = Path(os.environ['GITHUB_WORKSPACE']).resolve(strict=True)
    if len(sys.argv) != 2 or sys.argv[1] not in ('stage', 'vm', 'build'):
        raise ValueError('Usage: fba-action.py stage|vm|build')
    if sys.argv[1] == 'stage':
        stage(workspace)
        return
    config = json.loads((SDK / 'action-config.json').read_text())
    inputs(workspace, config['recipe'], ' '.join(config['packages']), config['library_path'])
    if sys.argv[1] == 'vm': vm(workspace, config)
    else: build(workspace, config)


if __name__ == '__main__':
    try:
        main()
    except (ValueError, KeyError, OSError, subprocess.CalledProcessError) as error:
        print(f'FBA Action: {error}', file=sys.stderr)
        sys.exit(1)
