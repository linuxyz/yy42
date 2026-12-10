"""Stage only the runnable toolchain and its runtime dependencies at the package root."""

import argparse
import os
from pathlib import Path
import shutil
import subprocess
from uuid import uuid4

from analyze_pe import inspect as inspect_pe

WINDOWS = os.name == 'nt'
SUFFIX = '.exe' if WINDOWS else ''


def windows_tool_dependencies(tools, source_dir, package_dir, licenses):
    license_dirs = {
        'libintl': 'gettext-runtime', 'libiconv': 'libiconv', 'libcharset': 'libiconv',
        'libwinpthread': 'libwinpthread', 'zlib': 'zlib', 'libzstd': 'zstd',
        'libgcc_s': 'gcc-libs',
    }
    copied = set()
    pending = list(tools)
    while pending:
        for name in inspect_pe(pending.pop())['imports']:
            source = source_dir / name
            if not source.is_file() or name.lower() in copied or (package_dir / name).exists():
                continue
            shutil.copy2(source, package_dir)
            copied.add(name.lower())
            pending.append(source)
            for prefix, directory in license_dirs.items():
                if name.lower().startswith(prefix):
                    shutil.copytree(source_dir.parent / 'share/licenses' / directory,
                                    licenses / directory, dirs_exist_ok=True)
                    break


def package_licenses(args, package_dir):
    licenses = package_dir / 'license'
    (licenses / 'tinycc').mkdir(parents=True)
    (licenses / 'libffi').mkdir()
    for name in ('COPYING', 'RELICENSING'):
        shutil.copy2(args.tinycc_source / name, licenses / 'tinycc')
    shutil.copy2(args.ffi_license, licenses / 'libffi')
    if WINDOWS and args.windows_dll_dir:
        windows_tool_dependencies((package_dir / 'libffi-8.dll', package_dir / 'libtcc.dll',
                                   package_dir / 'y1_g0x_support.dll'),
                                  args.windows_dll_dir, package_dir, licenses)
    (licenses / 'README.md').write_text(
        '# Third-party notices\n\n'
        '- TinyCC/libtcc: `tinycc/`. Source: https://github.com/TinyCC/tinycc/tree/79ba990875c3c316f8cd06672896063e38f40887\n'
        '- libffi: `libffi/`. Project: https://github.com/libffi/libffi\n',
        encoding='utf-8')


def verify_package(package_dir):
    package_dir = package_dir.resolve()
    work = package_dir.parent / ('yy42-package-' + uuid4().hex)
    work.mkdir()
    try:
        entry = work / 'smoke.y1'
        entry.write_text('out("ok\\n");\n', encoding='utf-8')
        for name in ('y1-g0', 'y1-g0x', 'y1-g1'):
            program = package_dir / (name + SUFFIX)
            result = subprocess.run([program, entry], cwd=work, capture_output=True,
                                    check=True, text=True, encoding='utf-8', timeout=60)
            if result.stdout != 'ok\n':
                raise SystemExit(f'{name}: unexpected output {result.stdout!r}')
    finally:
        if work.resolve().parent == package_dir.parent:
            shutil.rmtree(work)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--g0', type=Path, required=True)
    parser.add_argument('--g0x', type=Path, required=True)
    parser.add_argument('--native-g1', type=Path, required=True)
    parser.add_argument('--tinycc-source', type=Path, required=True)
    parser.add_argument('--ffi-license', type=Path, required=True)
    parser.add_argument('--windows-dll-dir', type=Path)
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()

    package_dir = args.output
    package_dir.mkdir(parents=True)
    shutil.copy2(args.g0 / ('y1-g0' + SUFFIX), package_dir)
    shutil.copytree(args.g0 / 'lib', package_dir / 'lib')
    if WINDOWS:
        shutil.copy2(args.g0 / 'libffi-8.dll', package_dir)

    shutil.copy2(args.g0x / ('y1-g0x' + SUFFIX), package_dir)
    for directory in ('include', 'builtins', 'tinycc'):
        shutil.copytree(args.g0x / directory, package_dir / directory)
    support = ('libtcc.dll', 'y1_g0x_support.dll') if WINDOWS else ('liby1_g0x_support.so',)
    for name in support:
        shutil.copy2(args.g0x / name, package_dir)

    shutil.copy2(args.native_g1 / ('y1-g1' + SUFFIX), package_dir)
    package_licenses(args, package_dir)
    verify_package(package_dir)


if __name__ == '__main__':
    main()
