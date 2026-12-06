"""Run the same Y1 corpus with two distinct generation binaries and compare results."""
from pathlib import Path
import argparse
import json
import subprocess
import sys
import uuid

ROOT = Path(__file__).resolve().parents[1]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('baseline', type=Path)
    parser.add_argument('candidate', type=Path)
    parser.add_argument('--filter', default='')
    args = parser.parse_args()
    baseline = args.baseline.resolve(strict=True)
    candidate = args.candidate.resolve(strict=True)
    if baseline == candidate:
        parser.error('Choose two different executable files')
    directory = ROOT / 'build' / 'reports' / ('cross-' + uuid.uuid4().hex)
    directory.mkdir(parents=True)
    results = []
    codes = []
    for name, binary in (('baseline', baseline), ('candidate', candidate)):
        report = directory / (name + '.json')
        print(name, binary, flush=True)
        result = subprocess.run([sys.executable, str(ROOT / 'tools/test.py'), str(binary),
                                 '--filter', args.filter, '--report', str(report)])
        codes.append(result.returncode)
        if not report.exists():
            raise SystemExit(f'Test runner did not produce {report}')
        results.append(json.loads(report.read_text(encoding='utf-8')))
    old, new = (result['observations'] for result in results)
    differences = []
    for name in sorted(set(old) | set(new)):
        if name not in old or name not in new:
            differences.append({'file': name, 'reason': 'missing execution observation'})
        elif (old[name]['exit'], old[name]['stdout']) != (new[name]['exit'], new[name]['stdout']):
            differences.append({'file': name, 'baseline': old[name], 'candidate': new[name]})
    summary = {'baseline': str(baseline), 'candidate': str(candidate),
               'runner_exit_codes': codes, 'compared': len(set(old) & set(new)),
               'differences': differences}
    (directory / 'comparison.json').write_text(json.dumps(summary, indent=2), encoding='utf-8')
    print(f'{summary["compared"]} cases compared; {len(differences)} stdout/exit differences')
    print(directory)
    raise SystemExit(bool(any(codes) or differences))


if __name__ == '__main__':
    main()
