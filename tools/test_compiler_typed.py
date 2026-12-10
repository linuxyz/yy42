"""Check typed C numeric kernels structurally and against interpreted benchmark outputs."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess
import uuid

ROOT = Path(__file__).resolve().parents[1]


def functions(source):
    pattern = r'(?:static void nr_region_\d+|\w+ (?:nr_leaf_\d+|y1_m_\w+__typed)|static YFlow cf_\d+)\([^;{}]*\)\{'
    for match in re.finditer(pattern, source):
        depth, position, quote = 1, match.end(), ''
        while depth:
            char = source[position]
            if quote:
                if char == '\\':
                    position += 1
                elif char == quote:
                    quote = ''
            elif char in '\"\'':
                quote = char
            elif char == '{':
                depth += 1
            elif char == '}':
                depth -= 1
            position += 1
        yield source[match.start():position]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--compiler', type=Path, default=ROOT / 'build/g0' / ('y1-g0c.exe' if os.name == 'nt' else 'y1-g0c'))
    parser.add_argument('--report', type=Path, default=ROOT / 'build/reports/compiler-typed.json')
    args = parser.parse_args()
    host = args.compiler.parent / ('y1-g0.exe' if os.name == 'nt' else 'y1-g0')
    work = ROOT / 'build/tests' / ('typed-c-' + uuid.uuid4().hex[:10])
    work.mkdir(parents=True)
    results = []
    for stem, n in [('fannkuch-redux-optimized', 7), ('spectral-norm', 100), ('n-body', 1000)]:
        source = ROOT / 'examples/benchmarks' / (stem + '.y1')
        expected = subprocess.check_output([str(host), str(source), str(n)], text=True, encoding='utf-8', timeout=120)
        reference_kernels = None
        for mode in ('0', '1', '2'):
            binary = work / (stem + '-O' + mode + ('.exe' if os.name == 'nt' else ''))
            subprocess.run([str(args.compiler), '-O' + mode, '--keep-c', str(source), '-o', str(binary)],
                           check=True, capture_output=True, timeout=180)
            actual = subprocess.check_output([str(binary), str(n)], text=True, encoding='utf-8', timeout=120)
            assert actual == expected, (stem, mode, actual, expected)
            manifest = json.loads(Path(str(binary) + '.build.json').read_text())
            kernels = [function for path in sorted(Path(manifest['c_directory']).rglob('*.c'))
                       for function in functions(path.read_text(encoding='utf-8'))]
            region = 'cf_' if stem.startswith('fannkuch') else 'nr_region_'
            assert any(region in function.split('{', 1)[0] for function in kernels), (stem, mode)
            for function in kernels:
                assert 'y_eval(' not in function, (stem, mode, function[:100])
                if not function.startswith('static YFlow cf_'):
                    assert 'YValue' not in function and 'YNode' not in function, (stem, mode, function[:100])
                assert 'y_cell_number(' not in function and 'y_cell_real(' not in function, (stem, mode, function[:100])
            if stem == 'spectral-norm':
                leaves = [function for function in kernels
                          if any(marker in function.split('{', 1)[0] for marker in ('nr_leaf_', '__typed'))]
                assert leaves and all('YCell' not in function for function in leaves), (stem, mode)
            if reference_kernels is None:
                reference_kernels = kernels
            else:
                assert kernels == reference_kernels, (stem, mode, 'typed lowering differs across checked modes')
            results.append({'benchmark': stem, 'n': n, 'mode': 'O' + mode, 'passed': True,
                            'typed_kernels': len(kernels), 'stdout': actual,
                            'source_sha256': hashlib.sha256(source.read_bytes()).hexdigest(),
                            'native_sha256': hashlib.sha256(binary.read_bytes()).hexdigest()})
            print(f'PASS {stem} -O{mode}: {len(kernels)} typed C kernels; output matches g0', flush=True)
    cases = [
        ('function-values', ROOT / 'tests/cases/function.y1', 0, 'ok\n', ''),
        ('bound-methods', ROOT / 'tests/corners/methods/direct_bound_lifetime.y0', 0, 'ok\n', ''),
        ('readonly-method', ROOT / 'tests/corners/methods/readonly_receiver.y0', 1, 'before\n', 'write through const binding'),
        ('expired-class-field', ROOT / 'tests/corners/methods/direct_expired_field.y0', 1, 'before\n', 'invalidated interior binding'),
        ('scalar-positions', ROOT / 'tests/corners/position_returns/direct_scalar_method.y0', 0, 'ok\n', ''),
        ('expired-position', ROOT / 'tests/corners/position_returns/direct_expired_method.y0', 1, 'before\n', 'invalidated interior binding'),
        ('class-defaults', ROOT / 'tests/corners/methods/direct_class_defaults.y0', 0, 'explicit\nfallback\nok\n', ''),
    ]
    for name, source, code, stdout, diagnostic in cases:
        for mode in ('0', '1', '2'):
            binary = work / (name + '-O' + mode + ('.exe' if os.name == 'nt' else ''))
            compiled = subprocess.run([str(args.compiler), '-O' + mode, '--keep-c', str(source), '-o', str(binary)],
                                      capture_output=True, text=True, encoding='utf-8', timeout=180)
            assert compiled.returncode == 0, (name, mode, compiled.stderr)
            actual = subprocess.run([str(binary)], capture_output=True, text=True, encoding='utf-8', timeout=120)
            assert (actual.returncode, actual.stdout) == (code, stdout) and diagnostic in actual.stderr, (name, mode, actual)
            manifest = json.loads(Path(str(binary) + '.build.json').read_text())
            assert manifest['lowering'] == 'direct', (name, mode)
            generated = Path(manifest['c_directory'])
            sources = [path.read_text(encoding='utf-8') for path in generated.rglob('*')
                       if path.suffix in ('.c', '.h')]
            assert sources and all(not re.search(r'\b(?:YValue|YCell|YNode)\b', text) for text in sources), (name, mode)
            if name in ('function-values', 'bound-methods'):
                assert any(re.search(r'typedef int32_t \(\*Y1Code_\d+\)\(Y1DirectContext \*, void \*, bool(?:, int32_t)?\);', text)
                           for text in sources), (name, mode)
            assert not any('liby1_native.a' in arg for arg in manifest['command']), (name, mode)
            results.append({'benchmark': name, 'mode': 'O' + mode, 'passed': True, 'stdout': actual.stdout})
            print(f'PASS {name} -O{mode}: typed C11 without interpreter value or slot types', flush=True)
    args.report.parent.mkdir(parents=True, exist_ok=True)
    args.report.write_text(json.dumps(results, indent=2), encoding='utf-8')


if __name__ == '__main__':
    main()
