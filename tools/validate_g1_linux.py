"""Build an isolated Linux bootstrap/runtime/QBE snapshot and test the g1 compiler."""
from concurrent.futures import ThreadPoolExecutor
import ctypes
import hashlib
import json
from pathlib import Path
import platform
import shutil
import subprocess
import sys
import tarfile

ROOT = Path(__file__).resolve().parents[1]


def run(args):
    subprocess.run(list(map(str, args)), cwd=ROOT, check=True)


def main():
    if sys.platform != 'linux':
        raise SystemExit('This validator builds and runs Linux binaries.')
    cc = shutil.which('cc')
    ar = shutil.which('ar')
    output = ROOT / 'build/g0'
    output.mkdir(parents=True, exist_ok=True)
    flags = ['-std=c11', '-O2', '-D_GNU_SOURCE', '-D_FILE_OFFSET_BITS=64', '-pthread',
             '-I' + str(ROOT / 'g0/include'), '-I' + str(ROOT / 'third_party/libffi')]
    sources = sorted((ROOT / 'g0').rglob('*.c'))

    def compile_one(source):
        obj = output / (source.relative_to(ROOT / 'g0').as_posix().replace('/', '_') + '.o')
        run([cc, *flags, '-c', source, '-o', obj])
        return source, obj

    with ThreadPoolExecutor(max_workers=2) as pool:
        objects = list(pool.map(compile_one, sources))
    run([cc, *[obj for source, obj in objects], '-lm', '-ldl', '-pthread', '-o', output / 'y1-g0'])
    runtime_objects = [obj for source, obj in objects if source.parent == ROOT / 'g0/runtime/shared']
    run([ar, 'rcs', output / 'liby1_runtime.a', *runtime_objects])
    shutil.copytree(ROOT / 'lib', output / 'lib', dirs_exist_ok=True)
    run([output / 'y1-g0', '--emit-builtin-modules', output / 'lib'])
    (output / 'lib/libraries.conf').write_text('c=libc.so.6\n', encoding='utf-8')
    (output / 'lib/sys/abi.y1').write_text(
        '// coding: utf-8\nusing Size = u' + str(ctypes.sizeof(ctypes.c_void_p) * 8) +
        ';\nusing Int = i32;\nusing Long = i' + str(ctypes.sizeof(ctypes.c_long) * 8) + ';\n', encoding='utf-8')
    # Use the system tar for Python 3.9 compatibility; archive identity is pinned.
    archive = ROOT / '.tools/qbe-1.3.tar.xz'
    expected = 'd587905d620dc5e1d2bfa7c2cc642b9b837aa89a3188c6e37b53d756cf66e320'
    if hashlib.sha256(archive.read_bytes()).hexdigest() != expected:
        raise SystemExit('QBE archive SHA-256 mismatch')
    with tarfile.open(archive, 'r:xz') as package:
        for member in package.getmembers():
            destination = (ROOT / '.tools' / member.name).resolve()
            if (ROOT / '.tools').resolve() not in destination.parents or member.issym() or member.islnk():
                raise SystemExit('Invalid QBE archive entry')
    run(['tar', '-xJf', archive, '-C', ROOT / '.tools'])
    run([sys.executable, ROOT / 'tools/build_qbe.py'])
    run([sys.executable, ROOT / 'tools/test_g1_compiler.py'])
    run([sys.executable, ROOT / 'tools/test_g1_benchmarks.py'])
    report = {'platform': platform.platform(), 'python': platform.python_version(),
              'compiler': subprocess.check_output([cc, '--version'], text=True).splitlines()[0],
              'g0_sha256': hashlib.sha256((output / 'y1-g0').read_bytes()).hexdigest(),
              'runtime_sha256': hashlib.sha256((output / 'liby1_runtime.a').read_bytes()).hexdigest(),
              'qbe_archive_sha256': expected, 'tests': json.loads((ROOT / 'build/reports/g1-qbe-tests.json').read_text()),
              'benchmark_correctness': json.loads((ROOT / 'build/reports/g1-benchmark-correctness.json').read_text())}
    (ROOT / 'build/reports/g1-linux-validation.json').write_text(json.dumps(report, indent=2), encoding='utf-8')


if __name__ == '__main__':
    main()
