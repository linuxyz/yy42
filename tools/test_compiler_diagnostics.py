"""Check source positions and shared diagnostic codes in g0c and g1c."""
from pathlib import Path
import os
import re
import subprocess
import uuid

ROOT = Path(__file__).resolve().parents[1]
SDK = ROOT / 'build/g0'
SUFFIX = '.exe' if os.name == 'nt' else ''
G0 = SDK / ('y1-g0' + SUFFIX)
G0C = SDK / ('y1-g0c' + SUFFIX)
G1C = [G0, '--no-warnings', ROOT / 'g1/compiler_main.y1']


def failed(command, code, *details, source=None):
    result = subprocess.run([str(arg) for arg in command], capture_output=True,
                            text=True, encoding='utf-8', timeout=60)
    assert result.returncode == 1, (command, result.returncode, result.stdout, result.stderr)
    assert all(detail in result.stderr for detail in (f'[{code}]', *details)), result.stderr
    if source is not None:
        path_pattern = re.escape(str(source)).replace(r'\\', r'[/\\]')
        assert re.search(path_pattern + rf':\d+:\d+: error: \[{code}\]', result.stderr), result.stderr


def main():
    work = ROOT / 'build/tests' / ('compiler-diagnostics-' + uuid.uuid4().hex[:10])
    work.mkdir(parents=True)
    source_cases = [
        ('E0120', 'fn consume(i32 arg) {} consume(true);', ('bool', 'i32')),
        ('E0121', 'fn consume(i32 arg) {} consume();', ('got 0',)),
        ('E0122', 'fn consume(i32[*] arg) {} const i32[*] items=[1]; consume(items);', ('writable',)),
        ('E0130', 'const i32 number=1; number=2;', ()),
        ('E1101', 'import ./absent;', ('absent.y0', 'absent.y1')),
    ]
    compilers = [('g0c', [G0C], '--emit-c'), ('g1c', G1C, '--emit-il')]
    for code, body, details in source_cases:
        entry = work / (code + '.y1')
        entry.write_text(body + '\n', encoding='utf-8')
        for tool, prefix, mode in compilers:
            output = work / (tool + '-' + code)
            failed([*prefix, mode, entry, '-o', output], code, *details, source=entry)
            assert not output.exists(), output

    dependency = work / '模块 错误.y1'
    dependency.write_text('// coding: utf-8\nfn bad(i32 arg { }\n', encoding='utf-8')
    entry = work / 'main.y1'
    entry.write_text('// coding: utf-8\nimport "./模块 错误" as broken;\n', encoding='utf-8')
    for tool, prefix, mode in compilers:
        failed([*prefix, mode, entry, '-o', work / tool], 'E0001', 'expected', source=dependency)

    entry.write_text('out(1);\n', encoding='utf-8')
    failed([G0C, '--emit-c', '-O0', entry], 'E1901', '--emit-c')
    failed([*G1C, '--emit-il', entry, '--output', work / 'il'], 'E1901', 'expected -o')
    missing_tool = work / ('missing-tool' + SUFFIX)
    failed([G0C, '--cc', missing_tool, entry, '-o', work / ('missing-cc' + SUFFIX)],
           'E1904', 'cannot run C compiler', str(missing_tool))
    target = 'amd64_win' if os.name == 'nt' else 'amd64_sysv'
    failed([*G1C, '--native', entry, '-o', work / ('missing-qbe' + SUFFIX),
            '--qbe', missing_tool, '--cc', G0, '--target', target, '--runtime-lib', SDK / 'liby1_runtime.a'],
           'E1904', '--qbe', str(missing_tool))
    failed([G0C, '--cc', G0, entry, '-o', work / ('native' + SUFFIX)],
           'E1905', 'exit', 'compile.rsp')
    assert not (work / ('native' + SUFFIX + '.c11') / '_main.c').exists()
    failed([*G1C, '--native', entry, '-o', work / ('qbe-native' + SUFFIX),
            '--qbe', G0, '--cc', G0, '--target', target, '--runtime-lib', SDK / 'liby1_runtime.a'],
           'E1905', 'QBE code generation', '_runtime.il', 'intermediates')
    entry.write_text('fn grow(const i32[] seen, i32[*] items) { items.append(1); out(seen.len); }\n'
                     'i32[*] items; grow(items, items);\n', encoding='utf-8')
    result = subprocess.run([str(G0C), '--emit-c', str(entry), '-o', str(work / 'warning')],
                            capture_output=True, encoding='utf-8', timeout=60)
    assert result.returncode == 0 and 'warning: [W0110]' in result.stderr, result.stderr

    entry.write_text(''.join(f'fn pick(i32[{size}] arg) {{}}\n' for size in range(1, 81)) +
                     'pick(true);\n', encoding='utf-8')
    failed([*G1C, '--emit-il', entry, '-o', work / 'long-diagnostic'],
           'E0120', 'pick(i32[1])', 'pick(i32[80])', source=entry)
    print('20 compiler diagnostic checks passed')


if __name__ == '__main__':
    main()
