"""Compile a runtime-only C11 client against the static and shared libraries."""
from pathlib import Path
import argparse
import json
import os
import subprocess
import uuid

ROOT = Path(__file__).resolve().parents[1]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('build', nargs='?', type=Path, default=ROOT/'build/g0')
    args = parser.parse_args()
    build = args.build.resolve()
    config = json.loads((build/'compile-settings.json').read_text())
    compiler = config['compiler']
    windows = os.name == 'nt'
    flags = ['-std=c11', '-pedantic-errors', '-Wall', '-Wextra', '-I'+str(ROOT/'g0/include')]
    suffix = '.exe' if windows else ''
    temp = build/'runtime-tests'
    temp.mkdir(exist_ok=True)
    extension = temp/('extension.dll' if windows else 'extension.so')
    subprocess.run([compiler,*flags,'-shared',*([] if windows else ['-fPIC']),
                    str(ROOT/'tests/native/runtime_extension.c'),'-o',str(extension)],check=True)
    for linkage in ['static','shared']:
        binary = temp/(linkage+suffix)
        link = [str(build/'liby1_runtime.a')]
        if linkage == 'shared':
            link = ([str(build/'liby1_runtime.dll.a')] if windows else
                    ['-L'+str(build),'-ly1_runtime','-Wl,-rpath,'+str(build)])
        subprocess.run([compiler,*flags,*(['-DY1_RUNTIME_SHARED'] if linkage=='shared' else []),
                        str(ROOT/'tests/native/runtime.c'),*link,*(['-lws2_32'] if windows else ['-lm','-ldl','-pthread']),
                        '-o',str(binary)],check=True)
        env = dict(os.environ)
        if windows: env['PATH'] = str(build)+os.pathsep+env.get('PATH','')
        result = subprocess.run([str(binary),str(temp/'runtime.bin'),str(extension)],
                                env=env,capture_output=True,text=True,encoding='utf-8')
        print(linkage+': '+result.stdout,end='')
        if result.returncode:
            raise SystemExit(result.stderr or f'exit {result.returncode}')
        standard = temp/(linkage+'-std'+suffix)
        subprocess.run([compiler,*flags,*(['-DY1_RUNTIME_SHARED'] if linkage=='shared' else []),
                        str(ROOT/'tests/native/runtime_std.c'),*link,*(['-lws2_32'] if windows else ['-lm','-ldl','-pthread']),
                        '-o',str(standard)],check=True)
        result = subprocess.run([str(standard),str(temp/('std-'+uuid.uuid4().hex))],
                                env=env,capture_output=True,text=True,encoding='utf-8',timeout=60)
        print(linkage+': '+result.stdout,end='')
        if result.returncode:
            raise SystemExit(result.stderr or f'exit {result.returncode}')



if __name__ == '__main__':
    main()

