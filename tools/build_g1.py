"""Stage the Y1 interpreter and a pinned g0 host in a distinct generation directory."""
from pathlib import Path
import argparse
import hashlib
import json
import os
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
BINARY_NAME = 'y1-g0.exe' if os.name == 'nt' else 'y1-g0'
DEFAULT_HOST = ROOT / 'build/g0' / BINARY_NAME
DEFAULT_BUILD_DIR = ROOT / 'build/g1'


def copy_if_changed(source, destination):
    source = Path(source)
    destination = Path(destination)
    if not destination.exists() or destination.read_bytes() != source.read_bytes():
        shutil.copy2(source, destination)
    return str(destination)


def stage(original=DEFAULT_HOST, target=DEFAULT_BUILD_DIR):
    original = original.resolve()
    target = target.resolve()
    if not original.is_file() or not (original.parent / 'lib').is_dir():
        raise SystemExit(f'g1 requires a built g0 executable and its sibling lib directory: {original}')
    if target == original.parent or target.is_relative_to(ROOT / 'g1'):
        raise SystemExit(f'g1 build directory must be separate from its host SDK and source: {target}')
    host = target / 'bootstrap'
    host.mkdir(parents=True, exist_ok=True)
    binary = host / BINARY_NAME
    copy_if_changed(original, binary)
    for dependency in original.parent.glob('*.dll' if os.name == 'nt' else '*.so'):
        copy_if_changed(dependency, host / dependency.name)
    shutil.copytree(original.parent / 'lib', host / 'lib', dirs_exist_ok=True, copy_function=copy_if_changed)
    for generator in ('generate_g1_host.py', 'generate_g1_builtins.py'):
        subprocess.run([sys.executable, str(ROOT / 'tools' / generator), '--check', '--host', str(binary)], check=True)
    shutil.copytree(ROOT / 'g1/src', target / 'src', dirs_exist_ok=True, copy_function=copy_if_changed)
    copy_if_changed(ROOT / 'g1/main.y1', target / 'main.y1')
    shutil.copytree(ROOT / 'g1/compiler', target / 'compiler', dirs_exist_ok=True, copy_function=copy_if_changed)
    copy_if_changed(ROOT / 'g1/compiler_main.y1', target / 'compiler_main.y1')
    for entry in ('main.y1', 'compiler_main.y1'):
        subprocess.run([str(binary), '--check', str(target / entry)], check=True)
    sources = {path.relative_to(target).as_posix(): hashlib.sha256(path.read_bytes()).hexdigest()
               for path in [target / 'main.y1', *sorted((target / 'src').glob('*.y1'))]}
    data = {'generation': 'g1', 'implementation': 'Y1', 'kind': 'interpreter',
            'stage': 'bootstrap', 'entry': 'main.y1', 'host': binary.relative_to(target).as_posix(),
            'host_sha256': hashlib.sha256(binary.read_bytes()).hexdigest(), 'sources': sources}
    (target / 'generation.json').write_text(json.dumps(data, indent=2), encoding='utf-8')
    compiler_sources = [target / 'compiler_main.y1', *sorted((target / 'compiler').rglob('*')),
                        *sorted((target / 'src').glob('*.y1'))]
    compiler_data = {'generation': 'g1', 'implementation': 'Y1', 'kind': 'compiler',
                     'stage': 'bootstrap', 'entry': 'compiler_main.y1', 'backends': ['qbe'],
                     'host': data['host'], 'host_sha256': data['host_sha256'], 'runtime_abi': 1,
                     'sources': {path.relative_to(target).as_posix(): hashlib.sha256(path.read_bytes()).hexdigest()
                                 for path in compiler_sources if path.is_file()}}
    (target / 'compiler-generation.json').write_text(json.dumps(compiler_data, indent=2), encoding='utf-8')
    if os.name == 'nt':
        (target/'y1-g1c.cmd').write_text('@echo off\n"%~dp0bootstrap\\y1-g0.exe" --no-warnings "%~dp0compiler_main.y1" %*\nexit /b %errorlevel%\n', encoding='ascii')
        for name in ['y1-g1.cmd','yy42-g1.cmd']:
            (target/name).write_text('@echo off\n"%~dp0bootstrap\\y1-g0.exe" "%~dp0main.y1" %*\nexit /b %errorlevel%\n',encoding='ascii')
    else:
        compiler_launcher=target/'y1-g1c'
        compiler_launcher.write_text('#!/bin/sh\nset -eu\nroot=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)\nexec "$root/bootstrap/y1-g0" --no-warnings "$root/compiler_main.y1" "$@"\n',encoding='utf-8')
        compiler_launcher.chmod(0o755)
        launcher=target/'y1-g1'
        launcher.write_text('#!/bin/sh\nset -eu\nroot=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)\nexec "$root/bootstrap/y1-g0" "$root/main.y1" "$@"\n',encoding='utf-8')
        launcher.chmod(0o755)
    return binary, target / 'main.y1'


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--host', type=Path, default=DEFAULT_HOST, help='g0 executable from the chosen SDK')
    parser.add_argument('--build-dir', type=Path, default=DEFAULT_BUILD_DIR, help='g1 output directory')
    args = parser.parse_args()
    binary, entry = stage(args.host, args.build_dir)
    print(f'g1 interpreter and compiler staged in {entry.parent}')
    print(f'Pinned bootstrap host: {binary}')
