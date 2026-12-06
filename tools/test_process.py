"""Check the native process bridge, argv encoding, stream capture and path helpers."""
from pathlib import Path
import argparse
import concurrent.futures
import json
import os
import subprocess
import sys
import tempfile
import uuid

ROOT = Path(__file__).resolve().parents[1]


def quote(value):
    return json.dumps(str(value), ensure_ascii=False).replace('\\u0000', '\\0')


def main():
    sys.stdout.reconfigure(encoding="utf-8")
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('binary', nargs='?', type=Path, default=ROOT/'build/g0'/('y1-g0.exe' if os.name=='nt' else 'y1-g0'))
    args = parser.parse_args()
    binary = args.binary.resolve(strict=True)
    work = Path(tempfile.gettempdir())/('yy42-process-'+uuid.uuid4().hex)
    work.mkdir()
    child_dir = work/'cwd space 中'
    child_dir.mkdir()
    def command(code, extra=()):
        return '['+', '.join(quote(value) for value in [sys.executable, '-X', 'utf8', '-c', code, *extra])+']'
    prelude = 'import sys/process; import sys/fs; i32 status; str output; str diagnostic;\n'
    cases = []
    def add(name, body, error='', script_args=()):
        path = work/(name+'.y1')
        path.write_text('// coding: utf-8\n'+prelude+body+('' if error else '\nout("ok\\n");\n'), encoding='utf-8')
        cases.append((name, path, error, script_args))
    argv = ['', 'a b', 'quote"inside', 'trail\\', '&literal', '中😀']
    encoded_args = '[' + ','.join(quote(value) for value in argv) + ']'
    add('host_arguments', f'str[*] supplied=process.args(); assert(supplied=={encoded_args}); supplied[0]="changed"; assert(process.args()[0]==""); assert(!process.is_terminal(1) && !process.is_terminal(2));', script_args=argv)
    add('invalid_stream', 'process.is_terminal(3);', 'terminal stream')
    add('arguments', f'status, output, diagnostic=process.run({command("import sys; sys.stdout.write(chr(124).join(sys.argv[1:]))", argv)}); assert(status==0 && output=={quote("|".join(argv))} && diagnostic=="");')
    add('stdin', f'status, output, diagnostic=process.run({command("import sys; sys.stdout.reconfigure(newline=chr(0)[:0]); sys.stdout.write(sys.stdin.read().upper())")},"hello 中😀\\n"); assert(status==0 && output=="HELLO 中😀\\n");')
    nonzero_child = command('import sys; sys.stderr.write("failure"); sys.exit(7)')
    add('nonzero', f'status, output, diagnostic=process.run({nonzero_child}); assert(status==7 && diagnostic=="failure");')
    add('binary', f'u8[*] input=[u8(0),u8(255),u8(1)]; u8[*] data; u8[*] errors; status,data,errors=process.run_bytes({command("import sys; sys.stdout.buffer.write(sys.stdin.buffer.read()[::-1]); sys.stderr.buffer.write(bytes([255,0]))")},input); assert(status==0 && data==[u8(1),u8(255),u8(0)] && errors==[u8(255),u8(0)]);')
    payload = 'x'*200000
    duplex_child = command('import sys; sys.stderr.write("e"*200000); sys.stderr.flush(); sys.stdout.write(sys.stdin.read())')
    add('duplex', f'str input={quote(payload)}; status,output,diagnostic=process.run({duplex_child},input); assert(status==0 && output==input && length(diagnostic)==200000);')
    add('directory', f'status,output,diagnostic=process.run({command("import os,sys; sys.stdout.write(os.getcwd())")},"",{quote(child_dir)}); assert(status==0 && fs.canonical(output)==fs.canonical({quote(child_dir)}));')
    add('environment', 'str value; bool available; value,available=process.env("YY42_PROCESS_UNICODE"); assert(available && value=="中😀"); value,available=process.env("YY42_PROCESS_MISSING_424242"); assert(!available && value=="");')
    add('paths', f'const str folder={quote(child_dir)}; str joined=fs.join(folder,"file.ssa"); assert(fs.is_absolute(fs.absolute(joined))); assert(fs.filename(joined)=="file.ssa" && fs.extension(joined)==".ssa"); assert(fs.canonical(fs.parent(joined))==fs.canonical(folder)); import std/fs as files; files.write_text(joined,"中😀\\n"); assert(files.read_text(joined)=="中😀\\n"); assert(fs.unlink(joined));')
    add('empty_argv', 'str[*] arguments; status,output,diagnostic=process.run(arguments);', 'nonempty executable')
    add('missing_program', 'str[*] arguments=["yy42_no_such_program_424242"]; status,output,diagnostic=process.run(arguments);', 'process startup')
    add('nul_argv', 'str[*] arguments=["bad\\0name"]; status,output,diagnostic=process.run(arguments);', 'contains NUL')
    add('bad_utf8', f'status,output,diagnostic=process.run({command("import sys; sys.stdout.buffer.write(bytes([255]))")});', 'invalid UTF-8')
    def run(case):
        name, source, error, script_args = case
        env = dict(os.environ, YY42_PROCESS_UNICODE='中😀')
        env.pop('YY42_PROCESS_MISSING_424242', None)
        result = subprocess.run([str(binary), str(source), *script_args], capture_output=True, encoding='utf-8', env=env, timeout=40)
        ok = (result.returncode!=0 and error in result.stderr) if error else (result.returncode==0 and result.stdout=='ok\n' and not result.stderr)
        return None if ok else {'case':name,'exit':result.returncode,'stdout':result.stdout[:500],'stderr':result.stderr[:2000]}
    with concurrent.futures.ThreadPoolExecutor(max_workers=3) as pool:
        failures = [result for result in pool.map(run, cases) if result]
    report = ROOT/'build/reports/process-tests.json'
    report.parent.mkdir(parents=True, exist_ok=True)
    report.write_text(json.dumps({'total':len(cases),'passed':len(cases)-len(failures),'failures':failures}, ensure_ascii=False, indent=2), encoding='utf-8')
    for failure in failures:
        print(json.dumps(failure, ensure_ascii=False))
    print(f'{len(cases)-len(failures)}/{len(cases)} process/path tests passed')
    raise SystemExit(bool(failures))


if __name__ == '__main__':
    main()
