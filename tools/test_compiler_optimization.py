"""Check managed AOT numeric writeback after a failed assignment or array lookup."""
import argparse
from contextlib import contextmanager
import json
import os
from pathlib import Path
import subprocess
import tempfile
import shutil
import uuid

ROOT = Path(__file__).resolve().parents[1]


@contextmanager
def scratch_directory():
    # Inherit the user's Temp ACL, as the other Windows compiler runners do.
    root = Path(tempfile.gettempdir()).resolve()
    folder = root/('yy42-native-writeback-'+uuid.uuid4().hex)
    folder.mkdir()
    try:
        yield folder
    finally:
        if folder.resolve().parent != root or folder.is_symlink():
            raise RuntimeError('Unexpected compiler test directory')
        shutil.rmtree(folder)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('compiler', nargs='?', type=Path, default=ROOT/'build/g0'/('y1-g0c.exe' if os.name == 'nt' else 'y1-g0c'))
    parser.add_argument('--report', type=Path, default=ROOT/'build/reports/compiler-optimization.json')
    parser.add_argument('--modes', nargs='+', choices=['0','2','x'], default=['0','2','x'])
    args = parser.parse_args()
    compiler = args.compiler.resolve(strict=True)
    cases = [
        ('overflow', 'i8 number=i8(127);i32[2] values;values[0]=11;while(true){number+=i8(1);}', 127, [11, 0], 'overflow'),
        ('bounds', 'i32 number=4;i32[2] values;i32 i;while(i<3){values[i]=number;number+=2;i+=1;}', 8, [4, 6], 'array index out of bounds'),
        ('float-bounds', 'f64 number=4.0;f64[2] values;i32 i;while(i<3){values[i]=number;number+=2.0;i+=1;}', 8.0, [4.0, 6.0], 'array index out of bounds'),
        ('float-division', 'f64 number=1.0;f64[2] values;while(true){values[0]=number;number/=0.0;}', 1.0, [1.0, 0.0], 'division by zero'),
        ('float-overflow', 'f64 number=1e308;f64[2] values;while(true){values[0]=number;number*=2.0;}', 1e308, [1e308, 0.0], 'non-finite'),
        ('mixed-unsigned-overflow', 'u32 number=u32(65536);u32[2] values;f64 marker;while(true){values[0]=number;marker+=1.0;number*=u32(65536);}', 65536, [65536, 0], 'overflow'),
    ]
    results = []
    with scratch_directory() as temporary:
        for mode in args.modes:
            for name, source, number, values, error in cases:
                folder = Path(temporary)/(name+'-'+mode)
                folder.mkdir()
                entry = folder/'entry.y1'
                # Keep the managed backend active so its unwind state can be inspected.
                entry.write_text('class Managed { ~Managed() {} }; Managed owner = new();\n'+source,
                                 encoding='utf-8')
                program = folder/('app.exe' if os.name == 'nt' else 'app')
                command = [str(compiler), '-O'+mode, '--keep-c']
                if mode == 'x':
                    command += ['--checks=all', '--fp=strict']
                subprocess.run([*command, str(entry), '-o', str(program)], check=True, capture_output=True, timeout=120)
                manifest = json.loads(Path(str(program)+'.build.json').read_text(encoding='utf-8'))
                main = Path(manifest['c_directory'])/'_main.c'
                text = main.read_text(encoding='utf-8')
                if text.count('if(setjmp(y->failure)){') != 1:
                    raise RuntimeError(f'Missing managed unwind entry in {main}')
                text = text.replace('#include "_program.h"', '#include "_program.h"\nvoid test_unwind(Y*);', 1)
                text = text.replace('if(setjmp(y->failure)){', 'if(setjmp(y->failure)){test_unwind(y);', 1)
                number_check = f'y_cell_real(n->cell)=={number}' if isinstance(number,float) else f'!y_int_compare(y_cell_value(n->cell).integer,y_int({number}))&&n->cell->scalar=={number}'
                element_read = 'y_item_real' if isinstance(number,float) else 'y_item_integer'
                text += f'''
void test_unwind(Y*y){{
 YBinding*n=y_find(y->globals,"number"),*v=y_find(y->globals,"values");
 YAggregate*a=y_cell_aggregate(v->cell);
 bool ok=!y->scalar_context&&({number_check})
   &&{element_read}(a,0)=={values[0]}&&{element_read}(a,1)=={values[1]};
 puts(ok?"unwind-ok":"unwind-bad");
}}
'''
                main.write_text(text, encoding='utf-8')
                # Rebuild the changed translation unit before replaying the link.
                link = manifest['command']
                objects = manifest['objects']
                msvc = '/std:c11' in link
                main_object = next(path for path in objects if Path(path).name == ('_main.c.obj' if msvc else '_main.c.o'))
                compile_flags = link[:link.index(objects[0])]
                compile_args = ['/c', str(main), '/Fo'+main_object] if msvc else ['-c', str(main), '-o', main_object]
                subprocess.run([*compile_flags, *compile_args],
                               check=True, capture_output=True, timeout=120)
                subprocess.run(link, check=True, capture_output=True, timeout=120)
                ran = subprocess.run([str(program)], capture_output=True, text=True, encoding='utf-8', timeout=30)
                passed = ran.returncode == 1 and ran.stdout == 'unwind-ok\n' and error in ran.stderr
                result = dict(case=name, mode=mode, passed=passed, exit=ran.returncode, stdout=ran.stdout, stderr=ran.stderr)
                results.append(result)
                if not passed:
                    print(json.dumps(result), flush=True)
    args.report.parent.mkdir(parents=True, exist_ok=True)
    args.report.write_text(json.dumps(results, indent=2), encoding='utf-8')
    passed = sum(r['passed'] for r in results)
    print(f'{passed}/{len(results)} native error writeback checks passed')
    raise SystemExit(passed != len(results))


if __name__ == '__main__':
    main()
