"""Stage the Y1 interpreter and a pinned g0 host in a distinct generation directory."""
from pathlib import Path
import hashlib
import json
import os
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]


def copy_if_changed(source, destination):
    source = Path(source)
    destination = Path(destination)
    if not destination.exists() or destination.read_bytes() != source.read_bytes():
        shutil.copy2(source, destination)
    return str(destination)


def stage():
    target = ROOT / 'build/g1'
    host = target / 'bootstrap'
    host.mkdir(parents=True, exist_ok=True)
    binary_name = 'y1-g0.exe' if os.name == 'nt' else 'y1-g0'
    original = ROOT / 'build/g0' / binary_name
    subprocess.run([sys.executable, str(ROOT / 'tools/generate_g1_host.py'), '--check'], check=True)
    for source in [original, *original.parent.glob('*.dll')]:
        destination = host / source.name
        copy_if_changed(source, destination)
    shutil.copytree(original.parent / 'lib', host / 'lib', dirs_exist_ok=True, copy_function=copy_if_changed)
    shutil.copytree(ROOT / 'g1/src', target / 'src', dirs_exist_ok=True, copy_function=copy_if_changed)
    copy_if_changed(ROOT / 'g1/main.y1', target / 'main.y1')
    sources = {path.relative_to(target).as_posix(): hashlib.sha256(path.read_bytes()).hexdigest()
               for path in [target / 'main.y1', *sorted((target / 'src').glob('*.y1'))]}
    data = {'generation': 'g1', 'implementation': 'Y1', 'kind': 'interpreter',
            'stage': 'bootstrap', 'entry': 'main.y1', 'host': 'bootstrap/' + binary_name,
            'host_sha256': hashlib.sha256(original.read_bytes()).hexdigest(), 'sources': sources}
    (target / 'generation.json').write_text(json.dumps(data, indent=2), encoding='utf-8')
    if os.name == 'nt':
        (target / 'yy42-g1.cmd').write_text(
            '@echo off\n"%~dp0bootstrap\\y1-g0.exe" "%~dp0main.y1" %*\nexit /b %errorlevel%\n',
            encoding='ascii')
    binary = host / binary_name
    subprocess.run([str(binary), '--check', str(target / 'main.y1')], check=True)
    return binary, target / 'main.y1'


if __name__ == '__main__':
    binary, entry = stage()
    print(f'g1 Y1 interpreter staged: {entry}')
    print(f'Pinned bootstrap host: {binary}')
