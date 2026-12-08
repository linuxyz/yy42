"""Exercise persistent REPL sessions through the actual command line."""
from pathlib import Path
import argparse
import concurrent.futures
import json
import os
import subprocess

ROOT = Path(__file__).resolve().parents[1]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('binary', nargs='?', type=Path,
                        default=ROOT/'build/g0'/('y1-g0.exe' if os.name=='nt' else 'y1-g0'))
    args = parser.parse_args()
    binary = args.binary.resolve(strict=True)
    cases = [
        ('empty', '', '', 0, ''),
        ('persistent', 'i32 value=40;\nvalue+=2;\nvalue\n:type value\n', '42\ni32\n', 0, ''),
        ('effects once', 'out("once\\n");\ni32 x=2;\nx\nx\n', 'once\n2\n2\n', 0, ''),
        ('multiline function', 'fn twice(i32 x) i32 {\nreturn x*2;\n}\ntwice(21)\n', '42\n', 0, ''),
        ('continuation', '1 +\n2\n', '3\n', 0, ''),
        ('block comment', '/* a\nb */ i32 value=7;\nvalue\n', '7\n', 0, ''),
        ('unicode', 'str text="中😀";\nlength(text)\ntext\n', '2\n"中😀"\n', 0, ''),
        ('values', 'true\n\'中\'\n[1,2]\n', 'true\n\'中\'\n[1, 2]\n', 0, ''),
        ('rectangle', 'i32[2,2] m=[[1,2],[3,4]];\nm\n', '[[1, 2], [3, 4]]\n', 0, ''),
        ('tuple', 'fn pair() (i32,bool){return 42,true;}\npair()\n', '(42, true)\n', 0, ''),
        ('input', 'in()\nhello\n', '("hello", true)\n', 0, ''),
        ('type query no effect', 'i32 calls;\nfn next() i32 {calls+=1;return calls;}\n:type next()\ncalls\nnext()\n', 'i32\n0\n1\n', 0, ''),
        ('compile rollback', 'i32 bad=missing;\ni32 bad=7;\nbad\n', '7\n', 1, 'unknown name: missing'),
        ('whole cell rollback', 'out("must not run"); i32 x=missing;\ni32 x=9;\nx\n', '9\n', 1, 'unknown name: missing'),
        ('overload rollback', 'fn f(i32 x)i32{return x;}\nfn f(str x)i32{return missing;}\nf(7)\nfn f(str x)i32{return length(x);}\nf("abc")\n', '7\n3\n', 1, 'unknown name: missing'),
        ('scope rollback', 'struct Bad { missing x; };\ni32 x=4;\nx\n', '4\n', 1, 'unknown name: missing'),
        ('runtime recovery', 'i32 x=10;\nx=11; i32 crash=1/0;\nx\n', '11\n', 1, 'division by zero'),
        ('numeric region recovery', 'f64[*] a=[1.0];\nfor(i32 i=0;i<2;i+=1){a[0]+=sqrt(4.0);a[2]=0.0;}\na\na=[10.0,20.0];\nfor(i32 j=0;j<2;j+=1){a[0]+=sqrt(9.0);}\na\n', '[3]\n[16, 20]\n', 1, 'array index out of bounds'),
        ('duplicate rejected', 'i32 x=1;\ni32 x=2;\nx\n', '1\n', 1, 'duplicate name: x'),
        ('link rollback', 'extern ("yy42_nonexistent_library_4242") {fn absent();}\ni32 absent=7;\nabsent\n', '7\n', 1, 'cannot load external library'),
        ('native cleanup after link error', 'extern {fn native_abs(i32 n)i32 as "abs";}\nclass R {~R(){out(native_abs(-7));}};\nR r=new();\nextern ("yy42_nonexistent_library_4242") {fn absent();}\n:quit\n', '7', 1, 'cannot load external library'),
        ('import identity', 'import ./tests/cases/modules/value as a;\na.n=7;\nimport ./tests/cases/modules/value as b;\nb.get()\n', '7\n', 0, ''),
        ('reset', 'i32 x=1;\n:reset\ni32 x=2;\nx\n', '2\n', 0, ''),
        ('reset cleanup', 'class Resource {~Resource(){out("closed\\n");}};\nResource r=new();\n:reset\ni32 r=3;\nr\n', 'closed\n3\n', 0, ''),
        ('final cleanup', 'class Resource {~Resource(){out("closed\\n");}};\nResource r=new();\n:quit\n', 'closed\n', 0, ''),
        ('cancel', 'fn abandoned() {\n:cancel\ni32 x=3;\nx\n', '3\n', 0, ''),
        ('incomplete EOF', 'fn unfinished() {\n', '', 1, 'incomplete input'),
        ('command error', ':unknown\n42\n', '42\n', 1, 'unknown REPL command'),
        ('IR error keeps scalar writes', 'i32 x;\nx=7; i32 fail=1/0;\nfn slot()i32&{return x;}\nslot()\n', '7\n', 1, 'division by zero'),
        ('IR error keeps array writes', 'i32[1] a;\na[0]=7; i32 fail=1/0;\na==[7]\n', 'true\n', 1, 'division by zero'),
        ('position result', 'i32 value;\nfn slot()i32&{return value;}\nslot()=7;\nvalue\n:type slot()\n', '7\ni32\n', 0, ''),
        ('borrowed receiver error cleanup', 'struct Counter{i32 x;fn get()i32{return this.x;}};\nfn()i32 saved;\nfn crash(){Counter local;saved=local.get;i32 fail=1/0;}\ncrash();\nsaved()\n42\n', '42\n', 1, 'invalidated interior binding'),
        ('quit', ':quit\nout("must not run");\n', '', 0, ''),
    ]
    def run(item):
        case,explicit=item
        name,source,output,code,error=case
        command=[str(binary), *(['repl'] if explicit else [])]
        try:
            result=subprocess.run(command,input=source,text=True,encoding='utf-8',
                                  capture_output=True,cwd=ROOT,timeout=15)
        except Exception as failure:
            return {'case':name,'explicit':explicit,'failure':str(failure)}
        if (result.returncode!=code or result.stdout!=output or
                (error and error not in result.stderr) or (not error and result.stderr)):
            return {'case':name,'explicit':explicit,'exit':result.returncode,
                    'stdout':result.stdout,'stderr':result.stderr}
        return None
    with concurrent.futures.ThreadPoolExecutor(max_workers=4) as pool:
        results=list(pool.map(run,[(case,explicit) for case in cases for explicit in (False,True)]))
    failures=[failure for failure in results if failure]
    total = len(cases)*2
    report = ROOT/'build/reports'/f'{binary.stem}-repl.json'
    report.parent.mkdir(parents=True, exist_ok=True)
    report.write_text(json.dumps({'total': total, 'passed': total-len(failures),
                                  'failures': failures}, ensure_ascii=False, indent=2), encoding='utf-8')
    for failure in failures:
        print(json.dumps(failure, ensure_ascii=False))
    print(f'{total-len(failures)}/{total} REPL tests passed')
    raise SystemExit(bool(failures))


if __name__ == '__main__':
    main()
