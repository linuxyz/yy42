"""End-to-end QBE tests: Y1 compiler -> per-module IL -> native runtime calls."""
import argparse
import json
import os
from pathlib import Path
import subprocess
import sys
from contextlib import nullcontext
import uuid

ROOT = Path(__file__).resolve().parents[1]


def run(command, *, check=True):
    result = subprocess.run(list(map(str, command)), cwd=ROOT, capture_output=True, text=True, encoding='utf-8', timeout=120)
    if check and result.returncode:
        raise AssertionError(f'{command}\n{result.stdout}\n{result.stderr}')
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--host', type=Path, default=ROOT / 'build/g0' / ('y1-g0.exe' if os.name == 'nt' else 'y1-g0'))
    parser.add_argument('--qbe', type=Path, default=ROOT / 'build/tools/qbe-1.3' / ('qbe.exe' if os.name == 'nt' else 'qbe'))
    parser.add_argument('--cc', default='C:/DevHome/.tools/llvm-mingw/bin/clang.exe' if os.name == 'nt' else 'cc')
    parser.add_argument('--runtime', type=Path, default=ROOT / 'build/g0/liby1_runtime.a')
    args = parser.parse_args()
    run([sys.executable, ROOT / 'tools/generate_g1_builtins.py', '--check', '--host', args.host])
    cases = [
        ('math', 'assert(sqrt(81.0)==9.0); assert(sin(0.0)==0.0); assert(cos(0.0)==1.0); assert(exp(0.0)==1.0); assert(log(1.0)==0.0); assert(atan2(0.0,1.0)==0.0); assert(floor(2.8)==2.0); assert(ceil(2.2)==3.0); assert(abs(-7)==7); assert(abs(f32(-2.5))==f32(2.5)); out(42); out("\\n中文\\0end\\n"); err("stderr\\n"); err(-9);', 0, '42\n中文\0end\n', 'stderr\n-9'),
        ('domain', 'out("before\\n"); f64 x=sqrt(-1.0);', 1, 'before\n', 'sqrt'),
        ('finite', 'f64 x=exp(1000.0);', 1, '', 'non-finite'),
        ('abs_overflow', 'i32 x=-2147483647-1; out(abs(x));', 1, '', 'overflow'),
        ('loop', 'i32 total; for(i32 i=0;i<1000;i+=1){total+=i32(sqrt(f64(i*i)));} out(total);', 0, '499500', ''),
        ('function', 'fn root(f64 x)f64{return sqrt(x);} assert(root(25.0)==5.0); out("ok");', 0, 'ok', ''),
        ('modules', 'import ./a; import ./b; assert(a.calc(4)==2); assert(b.calc(9)==3); out("ok");', 0, 'ABok', ''),
        ('module_result_overload', 'import ./a; import ./b; bool flag=a.calc(4); i32 number=b.calc(9); assert(flag&&number==3);out("ok");', 0, 'ABok', ''),
        ('array_copy', 'fn change(i32[] a){a[0]+=1;} i32[2] a=[1,2]; change(a); i32[2] b=a; b[0]=9; assert(a[0]==2); out(a[-1]);', 0, '2', ''),
        ('matrix', 'fn sum(const f64[,] a)f64{return a[0,0]+a[1,1];} f64[2,2] a=[[1.5,2.5],[3.5,4.5]]; out(sprintf("%.2f",sum(a))+"!");', 0, '6.00!', ''),
        ('results', 'fn pair(i32 x)(i32,i32){return x,x+1;} i32[2] a; a[0],a[1]=pair(4); out(a[0]); out(a[1]);', 0, '45', ''),
        ('scalar_position', 'i32 cell=1; fn location()i32&{out("L");return cell;} fn forward()i32&{return location();} fn read()const i32&{return cell;} fn delta()i32{out("R");return 6;} forward()+=delta(); out(read());', 0, 'LR7', ''),
        ('bounds', 'i32[2] a; out(a[2]);', 1, '', 'array'),
        ('shape', 'i32[2] a; i32[3] b; a=b;', 1, '', 'array'),
        ('view_tracks_growth', 'fn change(const i32[] a,i32[*] b){b.append(2);out(a.len);out(a[1]);} i32[*] x; x.append(1); change(x,x);', 0, '22', ''),
        ('saved_element_survives_growth', 'fn grow(i32[*] a)i32{a.append(2);return 3;} i32[*] x; x.append(1); x[0]=grow(x); out(x[0]);out(x[1]);', 0, '32', ''),
        ('saved_element_invalidated_by_replacement', 'fn replace(i32[*] a)i32{i32[*] b=[2]; a=b;return 3;} i32[*] x; x.append(1); x[0]=replace(x);', 1, '', 'array'),
        ('negative_bounds', 'i32[2] a; out(a[-3]);', 1, '', 'array'),
        ('negative_matrix', 'i32[2,2] a=[[1,2],[3,4]]; out(a[-1,-1]);', 0, '4', ''),
        ('pure_math_position', 'i32[2] a; a[1]=i32(sqrt(16.0)); out(a[1]);', 0, '4', ''),
        ('assignment_invalidated', 'i32[*] x; x.append(1); i32[*] y; y.append(2); y.append(3); x,x[0]=y,9;', 1, '', 'array'),
    ]
    reports = []
    temporary_root = ROOT / 'build/tests'
    temporary_root.mkdir(parents=True, exist_ok=True)
    with nullcontext(temporary_root / ('g1-qbe-' + uuid.uuid4().hex[:10])) as temp:
        work = Path(temp)
        work.mkdir()
        for name, source, expected_code, expected_out, expected_error in cases:
            case = work / name
            case.mkdir()
            program = case / 'main.y1'
            program.write_text('// coding: utf-8\n' + source, encoding='utf-8')
            for module, marker in [('a', 'A'), ('b', 'B')]:
                overload = ' fn calc(i32 x)bool{return x==4;}' if name == 'module_result_overload' else ''
                (case / f'{module}.y1').write_text(f'out("{marker}"); fn calc(i32 x)i32{{return i32(sqrt(f64(x)));}}' + overload, encoding='utf-8')
            output = case / 'ir'
            run([args.host, ROOT / 'g1/compiler_main.y1', '--emit-il', program, '-o', output])
            objects = []
            il_text = ''
            module_text = ''
            for relative in (output / 'modules.txt').read_text().splitlines():
                il = output / relative
                il_text += il.read_text(encoding='utf-8')
                if relative not in ('_runtime.il', '_main.il'):
                    module_text += il.read_text(encoding='utf-8')
                assembly = il.with_suffix('.s')
                obj = il.with_suffix('.o')
                run([args.qbe, '-t', 'amd64_win' if os.name == 'nt' else 'amd64_sysv', '-o', assembly, il])
                run([args.cc, '-c', assembly, '-o', obj])
                objects.append(obj)
            assert 'YValue' not in il_text and 'YVec' not in il_text
            for helper in ('array_index', 'array_position', 'array_validate'):
                assert 'call $y1_g1_' + helper not in module_text, (name, helper)
            # Both platform ABI selectors must accept the same runtime contracts.
            for relative in (output / 'modules.txt').read_text().splitlines():
                run([args.qbe, '-t', 'amd64_sysv' if os.name == 'nt' else 'amd64_win', '-o', case / 'alternate.s', output / relative])
            binary = case / ('native.exe' if os.name == 'nt' else 'native')
            libraries = ['-lws2_32'] if os.name == 'nt' else ['-lm', '-ldl', '-lpthread']
            run([args.cc, *objects, args.runtime, *libraries, '-o', binary])
            actual = run([binary], check=False)
            assert actual.returncode == expected_code, (name, actual)
            assert actual.stdout == expected_out, (name, repr(actual.stdout), repr(expected_out))
            assert expected_error in actual.stderr, (name, actual.stderr)
            if expected_code == 0:
                interpreted = run([args.host, program])
                compiler_warning = 'aliased composite arguments may be invalidated by array length changes'
                interpreter_stderr = ''.join(line for line in interpreted.stderr.splitlines(keepends=True)
                                             if ': warning:' not in line or compiler_warning not in line)
                assert (actual.stdout, actual.stderr) == (interpreted.stdout, interpreter_stderr), name
            reports.append({'case': name, 'passed': True})
            print(f'PASS {name}', flush=True)
            if name == 'function':
                native = case / ('driver.exe' if os.name == 'nt' else 'driver')
                run([args.host, ROOT / 'g1/compiler_main.y1', '--native', program, '-o', native,
                     '--qbe', args.qbe, '--cc', args.cc, '--target',
                     'amd64_win' if os.name == 'nt' else 'amd64_sysv', '--runtime-lib', args.runtime])
                assert run([native]).stdout == 'ok'
                reports.append({'case': 'native_driver', 'passed': True})
                print('PASS native_driver', flush=True)
        for name, source in [('unsupported', 'out(length("abc"));'), ('no_overload', 'sqrt(true);'),
                             ('readonly_position', 'i32 x; fn get()const i32&{return x;} get()=1;'),
                             ('readonly', 'fn write(i32[] a){a[0]=1;} const i32[2] x=[0,0]; write(x);'),
                             ('dynamic_parameter', 'fn grow(i32[*] a){a.append(1);} i32[2] x; grow(x);')]:
            program = work / f'{name}.y1'
            program.write_text(source, encoding='utf-8')
            output = work / f'{name}-ir'
            actual = run([args.host, ROOT / 'g1/compiler_main.y1', '--emit-il', program, '-o', output], check=False)
            assert actual.returncode != 0 and not output.exists(), (name, actual)
            reports.append({'case': name, 'passed': True})
            print(f'PASS {name}')
    report = ROOT / 'build/reports/g1-qbe-tests.json'
    report.parent.mkdir(parents=True, exist_ok=True)
    report.write_text(json.dumps(reports, indent=2), encoding='utf-8')
    print(f'{len(reports)} compiler cases passed')


if __name__ == '__main__':
    main()
