"""Build the g0x frontend and its runtime bridge using a supplied TinyCC SDK."""

import argparse
import os
from pathlib import Path
import shutil
import subprocess

ROOT = Path(__file__).resolve().parents[1]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--tinycc', type=Path, required=True,
                        help='TinyCC win32 build directory or Linux install prefix')
    parser.add_argument('--g0', type=Path, default=ROOT / 'build/g0')
    parser.add_argument('--output', type=Path, default=ROOT / 'build/g0x')
    args = parser.parse_args()
    sdk, tinycc, output = (path.resolve() for path in (args.g0, args.tinycc, args.output))
    windows = os.name == 'nt'
    header = tinycc / ('libtcc' if windows else 'include')
    tcc = tinycc / ('libtcc.dll' if windows else 'lib/libtcc.a')
    data = tinycc if windows else tinycc / 'lib/tcc'
    required = [sdk / 'compiler.path', sdk / 'liby1_core.a', sdk / 'liby1_native.a',
                sdk / 'liby1_runtime.a', header / 'libtcc.h', tcc,
                data / 'lib' / 'libtcc1.a' if windows else data / 'libtcc1.a']
    for path in required:
        if not path.is_file():
            parser.error(f'missing SDK file {path}')
    if output in (sdk, tinycc):
        parser.error('--output must be a separate directory')
    output.mkdir(parents=True, exist_ok=True)
    cc = (sdk / 'compiler.path').read_text().strip()
    libraries = ['-lws2_32', '-lshell32'] if windows else ['-lm', '-ldl', '-pthread']
    support = output / ('y1_g0x_support.dll' if windows else 'liby1_g0x_support.so')
    export = '-Wl,--export-all-symbols' if windows else '-Wl,-soname,liby1_g0x_support.so'
    subprocess.run([cc, '-shared', export, '-Wl,--whole-archive', sdk / 'liby1_native.a',
                    sdk / 'liby1_runtime.a', '-Wl,--no-whole-archive', *libraries, '-o', support], check=True)
    executable = output / ('y1-g0x.exe' if windows else 'y1-g0x')
    host_flags = ['-Wl,--stack,67108864'] if windows else ['-D_GNU_SOURCE']
    subprocess.run([cc, '-std=c11', '-O2', '-Wall', '-Wextra', '-DY1_G0X_ENTRY', *host_flags,
                    f'-I{ROOT / "g0/include"}', f'-I{header}', ROOT / 'g0/main.c', ROOT / 'g0x/main.c',
                    sdk / 'liby1_core.a', sdk / 'liby1_runtime.a', tcc, *libraries, '-o', executable], check=True)
    for name in ('include', 'lib', 'builtins'):
        shutil.copytree(sdk / name, output / name, dirs_exist_ok=True)
    if windows:
        shutil.copy2(tcc, output / tcc.name)
        ffi = sdk / 'libffi-8.dll'
        if ffi.is_file():
            shutil.copy2(ffi, output / ffi.name)
        for name in ('include', 'lib'):
            shutil.copytree(data / name, output / 'tinycc' / name, dirs_exist_ok=True)
    else:
        shutil.copytree(data, output / 'tinycc', dirs_exist_ok=True)
    print(executable)


if __name__ == '__main__':
    main()
