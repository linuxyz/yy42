"""Build native QBE copies of g1c, compare their IL, and optionally build g1."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import time
import uuid

from build_qbe import native_target

ROOT = Path(__file__).resolve().parents[1]
WINDOWS = os.name == 'nt'
SUFFIX = '.exe' if WINDOWS else ''
SDK = ROOT / 'build/g0'
ENTRY = ROOT / 'g1/compiler_main.y1'


def il_hashes(build):
    modules = (build / 'modules.txt').read_text(encoding='utf-8').splitlines()
    return {name: hashlib.sha256((build / name).read_bytes()).hexdigest() for name in modules}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--host', type=Path, default=SDK / ('y1-g0' + SUFFIX))
    parser.add_argument('--qbe', type=Path, default=ROOT / 'build/tools/qbe-1.3' / ('qbe' + SUFFIX))
    parser.add_argument('--cc', help='C toolchain for assembly and linking; defaults to the SDK compiler')
    parser.add_argument('--msvc-assembler', help='GNU assembler for QBE output when linking with MSVC link.exe')
    parser.add_argument('--runtime', type=Path, default=SDK / 'liby1_runtime.a')
    parser.add_argument('--source', type=Path, default=ENTRY, help='Y1 entry point of the compiler to build')
    parser.add_argument('--seed', type=Path, help='An existing native g1c to use in place of g0')
    parser.add_argument('--interpreter', action='store_true', help='Build and smoke-test native g1 with Stage 2')
    parser.add_argument('--build-dir', type=Path, default=ROOT / 'build/g1-self-host')
    parser.add_argument('--bin-dir', type=Path, help='Copy verified executables here using their final names')
    parser.add_argument('--timeout', type=int, default=1800, help='seconds per generation')
    args = parser.parse_args()
    for path in (args.seed or args.host, args.qbe, args.runtime, args.source):
        if not path.is_file():
            parser.error(f'required toolchain file is missing: {path}')
    if args.timeout <= 0:
        parser.error('--timeout must be positive')
    if args.msvc_assembler and not WINDOWS:
        parser.error('--msvc-assembler is only supported on Windows')
    cc = args.cc or os.environ.get('CC')
    compiler_path = args.runtime.resolve().parent / 'compiler.path'
    if not args.cc and args.msvc_assembler:
        cc = 'link.exe'
    elif not cc:
        cc = compiler_path.read_text(encoding='utf-8').strip() if compiler_path.is_file() else 'cc'
    target = native_target()
    args.build_dir.mkdir(parents=True, exist_ok=True)
    work = args.build_dir.resolve() / ('attempt-' + uuid.uuid4().hex[:12])
    work.mkdir()
    report_path = work / 'bootstrap.json'
    source = args.source.resolve()
    report = {'target': target, 'source': str(source), 'stages': [], 'reproducible': False}
    print(f'g1c bootstrap artifacts: {work}', flush=True)

    def build(label, compiler, output, input_source=source):
        bundle = Path(str(output) + '.g1-build')
        command = [*compiler, '--emit-il', str(input_source), '-o', str(bundle), '--trace']
        log = work / (label + '.log')
        stage = {'name': label, 'command': command, 'log': log.name}
        report['stages'].append(stage)
        print(f'{label}: {output.name}', flush=True)
        deadline = time.monotonic() + args.timeout

        def run(argv, phase, stream):
            stage['phase'] = phase
            remaining = deadline - time.monotonic()
            if remaining <= 0:
                raise RuntimeError(f'{label} timed out during {phase}; see {log}')
            try:
                result = subprocess.run(argv, cwd=ROOT, stdout=stream, stderr=subprocess.STDOUT,
                                        timeout=remaining)
            except subprocess.TimeoutExpired:
                raise RuntimeError(f'{label} timed out during {phase}; see {log}') from None
            stage['exit_code'] = result.returncode
            if result.returncode:
                raise RuntimeError(f'{label} failed during {phase} with exit code {result.returncode}; see {log}')

        with log.open('wb') as stream:
            # Let the compiler release its heap before launching the toolchain.
            run(command, 'emit IL', stream)
            inputs = (bundle / 'modules.txt').read_text(encoding='utf-8').splitlines()
            objects = []
            for name in inputs:
                module = bundle / name
                assembly = Path(str(module) + '.s')
                obj = Path(str(module) + ('.obj' if args.msvc_assembler else '.o'))
                run([str(args.qbe.resolve()), '-t', target, '-o', str(assembly), str(module)],
                    f'QBE {name}', stream)
                assemble = ([args.msvc_assembler, '-o', str(obj), str(assembly)] if args.msvc_assembler
                            else [cc, '-c', str(assembly), '-o', str(obj)])
                run(assemble, f'assemble {name}', stream)
                objects.append(str(obj))
            libraries = ['-lws2_32'] if WINDOWS else ['-lm', '-ldl', '-lpthread']
            response = bundle / 'link.rsp'
            if args.msvc_assembler:
                options = ['/nologo', '/subsystem:console', '/stack:67108864', '/defaultlib:msvcrt',
                           '/out:' + str(output), *objects, str(args.runtime.resolve()), 'ws2_32.lib']
            else:
                options = [*objects, str(args.runtime.resolve()), *libraries, '-o', str(output)]
                options = [option.replace('\\', '\\\\') for option in options]
            response.write_text(''.join('"' + option.replace('"', '\\"') +
                                        '"\n' for option in options), encoding='utf-8')
            run([cc, '@' + str(response)], 'link', stream)
        if not output.is_file():
            raise RuntimeError(f'{label} produced no executable; see {log}')
        return il_hashes(bundle)

    first = work / ('y1-g1c-stage1' + SUFFIX)
    second = work / ('y1-g1c-stage2' + SUFFIX)
    try:
        compiler = [str(args.host.resolve()), '--no-warnings', str(source)]
        if args.seed:
            warm = work / ('y1-g1c-seed-build' + SUFFIX)
            build('seed', [str(args.seed.resolve())], warm)
            compiler = [str(warm)]
        first_il = build('stage1', compiler, first)
        second_il = build('stage2', [str(first)], second)
        if first_il != second_il:
            different = sorted(name for name in first_il.keys() | second_il.keys()
                               if first_il.get(name) != second_il.get(name))
            raise RuntimeError('self-build IL differs: ' + ', '.join(different))
        report['reproducible'] = True
        report['modules'] = second_il
        smoke_source = work / 'smoke.y1'
        smoke_source.write_text('import std/fs; out("ok\\n");\n', encoding='utf-8')
        smoke_binary = work / ('smoke' + SUFFIX)
        build('stage2-smoke', [str(second)], smoke_binary, smoke_source)
        smoke = subprocess.run([str(smoke_binary)], cwd=ROOT, capture_output=True,
                               text=True, timeout=args.timeout)
        report['compiler_smoke'] = {'exit_code': smoke.returncode, 'stdout': smoke.stdout, 'stderr': smoke.stderr}
        if smoke.returncode != 0 or smoke.stdout != 'ok\n' or smoke.stderr:
            raise RuntimeError('Stage 2 compiler failed standalone program smoke test')
        if args.interpreter:
            interpreter = work / ('y1-g1-stage2' + SUFFIX)
            build('stage2-interpreter', [str(second)], interpreter, ROOT / 'g1/main.y1')
            smoke = subprocess.run([str(interpreter)], input='i32 x=40;\nx+=2;\nx\n:quit\n',
                                   cwd=ROOT, capture_output=True, text=True, timeout=args.timeout)
            report['interpreter'] = {'exit_code': smoke.returncode, 'output': smoke.stdout, 'stderr': smoke.stderr}
            if smoke.returncode != 0 or smoke.stdout.strip() != '42' or smoke.stderr:
                raise RuntimeError('Stage 2 interpreter failed REPL smoke test')
            print(f'Stage 2 interpreter passed REPL smoke test: {interpreter}', flush=True)
    except subprocess.TimeoutExpired:
        report['error'] = 'Stage 2 interpreter REPL smoke test timed out'
        print(report['error'], file=sys.stderr)
        return 1
    except (RuntimeError, OSError) as error:
        report['error'] = str(error)
        print(error, file=sys.stderr)
        return 1
    finally:
        report_path.write_text(json.dumps(report, indent=2) + '\n', encoding='utf-8')
    print(f'g1c self-build reproduced all {len(second_il)} IL files')
    if args.bin_dir:
        args.bin_dir.mkdir(parents=True, exist_ok=True)
        shutil.copy2(second, args.bin_dir / ('y1-g1c' + SUFFIX))
        if args.interpreter:
            shutil.copy2(interpreter, args.bin_dir / ('y1-g1' + SUFFIX))
    return 0


if __name__ == '__main__':
    sys.exit(main())
