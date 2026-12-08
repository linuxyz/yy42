"""Compile the unchanged benchmark Y1 sources with g1 and check native results."""
import argparse
import hashlib
import json
from pathlib import Path
import os
import subprocess
import uuid

ROOT = Path(__file__).resolve().parents[1]


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--host', type=Path, default=ROOT / 'build/g0' / ('y1-g0.exe' if os.name == 'nt' else 'y1-g0'))
    p.add_argument('--qbe', type=Path, default=ROOT / 'build/tools/qbe-1.3' / ('qbe.exe' if os.name == 'nt' else 'qbe'))
    p.add_argument('--cc', default='C:/DevHome/.tools/llvm-mingw/bin/clang.exe' if os.name == 'nt' else 'cc')
    a = p.parse_args()
    work = ROOT / 'build/tests' / ('g1-benchmarks-' + uuid.uuid4().hex[:10])
    work.mkdir(parents=True)
    report = []
    for stem, sizes in [('fannkuch-redux', [1, 5, 7]), ('fannkuch-redux-optimized', [1, 2, 5, 7, 8]), ('spectral-norm', [1, 3, 30, 100]), ('n-body', [0, 1, 1000])]:
        source = ROOT / 'examples/benchmarks' / (stem + '.y1')
        binary = work / (stem + ('.exe' if os.name == 'nt' else ''))
        subprocess.run([str(a.host), str(ROOT / 'g1/compiler_main.y1'), '--native', str(source), '-o', str(binary),
                        '--qbe', str(a.qbe), '--cc', a.cc, '--target', 'amd64_win' if os.name == 'nt' else 'amd64_sysv',
                        '--runtime-lib', str(ROOT / 'build/g0/liby1_runtime.a')], check=True, timeout=180)
        for n in sizes:
            expected = subprocess.check_output([str(a.host), str(source), str(n)], text=True, encoding='utf-8', timeout=120)
            actual = subprocess.check_output([str(binary), str(n)], text=True, encoding='utf-8', timeout=120)
            assert actual == expected, (stem, n, actual, expected)
            report.append({'benchmark': stem, 'n': n, 'passed': True, 'stdout': actual,
                           'source_sha256': hashlib.sha256(source.read_bytes()).hexdigest(),
                           'native_sha256': hashlib.sha256(binary.read_bytes()).hexdigest()})
            print(f'PASS {stem} n={n}', flush=True)
    output = ROOT / 'build/reports/g1-benchmark-correctness.json'
    output.parent.mkdir(parents=True, exist_ok=True)
    output.write_text(json.dumps(report, indent=2), encoding='utf-8')


if __name__ == '__main__':
    main()
