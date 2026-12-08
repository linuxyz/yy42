"""Complete the isolated Linux validator's g0 SDK for native benchmark builds."""
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]


def main():
    if sys.platform != 'linux':
        raise SystemExit('Linux required')
    output = ROOT / 'build/g0'
    cc = shutil.which('cc')
    flags = ['-std=c11', '-O2', '-D_GNU_SOURCE', '-D_FILE_OFFSET_BITS=64', '-pthread',
             '-I' + str(ROOT / 'g0/include'), '-I' + str(ROOT / 'third_party/libffi')]

    def run(command):
        subprocess.run(list(map(str, command)), cwd=ROOT, check=True)

    compiler_main = output / 'compiler_main.o'
    run([cc, *flags, '-DY1_COMPILER_ENTRY', '-c', ROOT / 'g0/main.c', '-o', compiler_main])
    for source in sorted((ROOT / 'g0/compiler').glob('*.c')):
        obj = output / (source.relative_to(ROOT / 'g0').as_posix().replace('/', '_') + '.o')
        run([cc, *flags, '-c', source, '-o', obj])
    core = [output / (source.relative_to(ROOT / 'g0').as_posix().replace('/', '_') + '.o')
            for source in sorted((ROOT / 'g0').rglob('*.c')) if source != ROOT / 'g0/main.c']
    run([cc, compiler_main, *core, '-lm', '-ldl', '-pthread', '-o', output / 'y1-g0c'])
    run([cc, output / 'main.c.o', *core, '-lm', '-ldl', '-pthread', '-o', output / 'y1-g0'])
    sources = [source for source in sorted((ROOT / 'g0').rglob('*.c'))
               if source != ROOT / 'g0/main.c' and source.parent not in (ROOT / 'g0/frontend', ROOT / 'g0/compiler', ROOT / 'g0/runtime/shared')]

    def compile_one(source):
        obj = output / ('native_' + source.relative_to(ROOT / 'g0').as_posix().replace('/', '_') + '.o')
        run([cc, *flags, '-DY1_AOT_ONLY', '-c', source, '-o', obj])
        return obj

    with ThreadPoolExecutor(max_workers=2) as pool:
        objects = list(pool.map(compile_one, sources))
    run(['ar', 'rcs', output / 'liby1_native.a', *objects])
    shutil.copytree(ROOT / 'g0/include', output / 'include', dirs_exist_ok=True)
    (output / 'builtins').mkdir(exist_ok=True)
    shutil.copy2(ROOT / 'g0/builtins/table.def', output / 'builtins/table.def')
    (output / 'compiler.path').write_text(cc + '\n', encoding='utf-8')
    print(output / 'y1-g0c', flush=True)


if __name__ == '__main__':
    main()
