"""Observe g1 numeric state after guest errors through the host REPL."""
import argparse
import json
import os
from pathlib import Path
import subprocess

ROOT = Path(__file__).resolve().parents[1]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('host', nargs='?', type=Path, default=ROOT/'build/g0'/('y1-g0.exe' if os.name == 'nt' else 'y1-g0'))
    parser.add_argument('--report', type=Path)
    args = parser.parse_args()
    cases = [
        ('bounds', 'i32[2] a;i32 n;while(n<3){a[n]=n+7;n+=1;}', '''
assert(v.read(v.read(engine.globals.find("a")).items[0]).integer==i256(7));
assert(v.read(v.read(engine.globals.find("a")).items[1]).integer==i256(8));
assert(v.read(engine.globals.find("n")).integer==i256(2));
''', 'array index out of bounds'),
        ('overflow', 'i32 number=2147483647;i32 progress;while(true){progress+=1;number+=1;}', '''
assert(v.read(engine.globals.find("number")).integer==i256(2147483647));
assert(v.read(engine.globals.find("progress")).integer==i256(1));
''', 'overflow'),
    ]
    results = []
    for name, program, checks, error in cases:
        source = 'import ./g1/src/runtime as rt;\nimport ./g1/src/value as v;\nrt.Engine engine=rt.create();\n'
        source += 'rt.run(engine,'+json.dumps(program)+');\n'+checks+'out("cache-ok\\n");\n'
        run = subprocess.run([str(args.host.resolve(strict=True)), 'repl'], input=source, cwd=ROOT,
                             capture_output=True, text=True, encoding='utf-8', timeout=120)
        passed = run.returncode == 1 and run.stdout == 'cache-ok\n' and error in run.stderr
        results.append(dict(case=name, passed=passed, exit=run.returncode, stdout=run.stdout, stderr=run.stderr))
        if not passed:
            print(json.dumps(results[-1]), flush=True)
    if args.report:
        args.report.parent.mkdir(parents=True, exist_ok=True)
        args.report.write_text(json.dumps(results, indent=2), encoding='utf-8')
    passed = sum(v['passed'] for v in results)
    print(f'{passed}/{len(results)} g1 scalar error-state checks passed')
    raise SystemExit(passed != len(results))


if __name__ == '__main__':
    main()
