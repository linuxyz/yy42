"""Build the verified upstream QBE 1.3 archive using the existing C toolchain."""
from pathlib import Path
import argparse
import concurrent.futures
import hashlib
import json
import os
import platform
import shutil
import subprocess
import tarfile

ROOT = Path(__file__).resolve().parents[1]
SHA256 = 'd587905d620dc5e1d2bfa7c2cc642b9b837aa89a3188c6e37b53d756cf66e320'


def native_target():
    machine = platform.machine().lower()
    if os.name == 'nt' and machine in ('amd64', 'x86_64'):
        return 'amd64_win'
    if platform.system() == 'Linux':
        if machine in ('aarch64', 'arm64'):
            return 'arm64'
        if machine in ('amd64', 'x86_64'):
            return 'amd64_sysv'
    raise SystemExit(f'Unsupported native QBE target: {platform.system()} {machine}')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--archive', type=Path, default=ROOT/'.tools/qbe-1.3.tar.xz')
    args = parser.parse_args()
    if not args.archive.exists():
        parser.error('Download https://c9x.me/compile/release/qbe-1.3.tar.xz to .tools first')
    if hashlib.sha256(args.archive.read_bytes()).hexdigest() != SHA256:
        parser.error('QBE archive SHA-256 mismatch')
    source = ROOT/'.tools/qbe-1.3'
    if not source.exists():
        with tarfile.open(args.archive, 'r:xz') as archive:
            archive.extractall(ROOT/'.tools', filter='data')
    compiler = os.environ.get('CC') or (r'C:\DevHome\.tools\llvm-mingw\bin\clang.exe' if os.name=='nt' else shutil.which('cc'))
    (source/'config.h').write_text('#define Deftgt T_' + native_target() + '\n', encoding='ascii')
    files = sorted(source.glob('*.c'))
    for architecture in ('amd64', 'arm64', 'rv64'):
        files += sorted((source/architecture).glob('*.c'))
    output = ROOT/'build/tools/qbe-1.3'
    output.mkdir(parents=True, exist_ok=True)
    newest = max(path.stat().st_mtime for path in source.rglob('*.h'))
    def compile_one(path):
        obj = output/(path.relative_to(source).as_posix().replace('/', '_')[:-2]+'.o')
        if not obj.exists() or obj.stat().st_mtime < max(newest, path.stat().st_mtime):
            subprocess.run([compiler, '-std=c99', '-O1', '-I'+str(source), '-c', str(path), '-o', str(obj)], check=True)
        return obj
    with concurrent.futures.ThreadPoolExecutor(max_workers=2) as pool:
        objects = list(pool.map(compile_one, files))
    binary = output/('qbe.exe' if os.name=='nt' else 'qbe')
    subprocess.run([compiler, *map(str, objects), '-o', str(binary)], check=True)
    (output/'upstream.json').write_text(json.dumps({'version':'1.3', 'url':'https://c9x.me/compile/release/qbe-1.3.tar.xz', 'archive_sha256':SHA256}, indent=2), encoding='utf-8')
    shutil.copy2(source/'LICENSE', output/'LICENSE')
    print(binary)


if __name__ == '__main__':
    main()
