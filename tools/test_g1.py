"""Execute Y1 programs through the Y1-written g1 interpreter and compare with g0."""
from pathlib import Path
import argparse
import concurrent.futures
import json
import os
import subprocess
import time
import hashlib
import sys
from build_g1 import DEFAULT_BUILD_DIR, DEFAULT_HOST, stage

ROOT = Path(__file__).resolve().parents[1]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--filter', default='')
    parser.add_argument('--jobs',type=int,default=4)
    parser.add_argument('--all', action='store_true', help='Include the complete algorithm corpus')
    parser.add_argument('--timeout', type=int, default=600, help='Seconds per program under each interpreter')
    parser.add_argument('--report', type=Path, default=ROOT / 'build/reports/g1-tests.json')
    parser.add_argument('--host', type=Path, default=DEFAULT_HOST, help='g0 executable used for both runs')
    parser.add_argument('--build-dir', type=Path, default=DEFAULT_BUILD_DIR, help='g1 staging directory')
    parser.add_argument('--retry-failed', action='store_true', help='Retry failures only when generation and case hashes match')
    args = parser.parse_args()
    if args.jobs<1: parser.error('--jobs must be positive')
    binary, entry = stage(args.host, args.build_dir)
    generation = json.loads((entry.parent / 'generation.json').read_text(encoding='utf-8'))
    previous = None
    if args.retry_failed:
        previous = json.loads(args.report.read_text(encoding='utf-8'))
        if previous.get('generation') != generation:
            parser.error('Cannot retry results from a different interpreter generation')
    cases = sorted((ROOT / 'g1/tests/programs').glob('*.y1'))
    cases += sorted((ROOT / 'tests/corners/position_returns').glob('*.y0'))
    cases += sorted((ROOT / 'tests/corners/storage').glob('ref_each*.y0'))
    if args.all:
        cases += sorted((ROOT / 'examples/algorithms').rglob('*.y1'))
    cases = [case for case in cases if args.filter in case.as_posix()]
    if previous:
        failures_by_path = {item['file']: item for item in previous['observations'] if not item['passed']}
        cases = [case for case in cases if case.relative_to(ROOT).as_posix() in failures_by_path]
        for case in cases:
            if hashlib.sha256(case.read_bytes()).hexdigest() != failures_by_path[case.relative_to(ROOT).as_posix()]['sha256']:
                parser.error(f'Cannot retry a changed test: {case}')
    if not cases:
        parser.error('No matching cases')

    units=[]
    for unit in sorted((ROOT/'g1/tests').glob('*.y1')):
        checked=subprocess.run([str(binary),str(unit)],cwd=ROOT,capture_output=True,encoding='utf-8',timeout=args.timeout)
        units.append({'file':unit.relative_to(ROOT).as_posix(),'sha256':hashlib.sha256(unit.read_bytes()).hexdigest(),
                      'passed':checked.returncode==0 and checked.stdout=='ok\n','exit':checked.returncode,
                      'stdout':checked.stdout,'stderr':checked.stderr})
        if not units[-1]['passed']: print('FAIL unit',unit.name,checked.stderr,flush=True)
    print(f"{sum(item['passed'] for item in units)}/{len(units)} g1 frontend units passed",flush=True)
    state=subprocess.run([sys.executable,str(ROOT/'tools/test_g1_scalar_state.py'),str(binary)],cwd=ROOT,
                         capture_output=True,encoding='utf-8',timeout=args.timeout)
    print(state.stdout,end='',flush=True)
    if state.returncode:print(state.stderr,flush=True)

    def run(case):
        metadata = {}
        content = case.read_bytes()
        for line in content.decode('utf-8-sig').splitlines():
            if line.startswith('// test: '):
                metadata = json.loads(line[9:])
        observations = []
        for command in ([str(binary), str(case)],
                        [str(binary), str(entry), str(case)]):
            try:
                process = subprocess.run([*command,*metadata.get('args',[])], cwd=ROOT, input=metadata.get('input', ''),
                                         capture_output=True, encoding='utf-8', timeout=args.timeout)
                observations.append({'exit': process.returncode, 'stdout': process.stdout,
                                     'stderr': process.stderr})
            except subprocess.TimeoutExpired:
                observations.append({'exit': -1, 'stdout': '', 'stderr': f'test timeout ({args.timeout}s)'})
        expected_error = metadata.get('error')
        phase = metadata.get('phase', 'run')
        if phase in ('compile', 'runtime'):
            expected_stdout = metadata.get('stdout', 'before\n' if phase == 'runtime' else '')
            passed = all(item['exit'] == 1 and ': error:' in item['stderr'] and item['stdout'] == expected_stdout for item in observations)
        elif expected_error:
            passed = all(item['exit'] != 0 and error in item['stderr']
                         for item, error in zip(observations, [metadata.get('g0_error', expected_error), expected_error]))
        else:
            passed = all(item['exit'] == 0 and item['stdout'] == metadata.get('stdout', 'ok\n')
                         for item in observations)
        if not passed:
            print('FAIL', case.relative_to(ROOT).as_posix(), observations[1]['stderr'].strip(), flush=True)
        return {'file': case.relative_to(ROOT).as_posix(), 'passed': passed,
                'sha256': hashlib.sha256(content).hexdigest(),
                'g0': observations[0], 'g1': observations[1]}

    start = time.monotonic()
    results=[]
    with concurrent.futures.ThreadPoolExecutor(max_workers=args.jobs) as pool:
        pending=[pool.submit(run,case) for case in cases]
        for future in concurrent.futures.as_completed(pending):
            results.append(future.result())
            if len(results)%25==0: print(f'{len(results)}/{len(cases)} comparisons completed',flush=True)
    results.sort(key=lambda item:item['file'])
    if previous:
        retried = {item['file']: item for item in results}
        merged = []
        for old in previous['observations']:
            replacement = retried.get(old['file'])
            if replacement:
                replacement['previous_attempts'] = [*old.get('previous_attempts', []),
                                                     {key: old[key] for key in ('passed', 'g0', 'g1')}]
            merged.append(replacement or old)
        results = merged
    failures = [item for item in results if not item['passed']]
    for item in failures:
        print(item['file'], item['g1']['stderr'].strip())
    report = args.report
    report.parent.mkdir(parents=True, exist_ok=True)
    report.write_text(json.dumps({'generation': generation, 'timeout_seconds': args.timeout,
                                  'units': units, 'total': len(results), 'passed': len(results)-len(failures),
                                  'scalar_state': {'passed':state.returncode==0,'stdout':state.stdout,'stderr':state.stderr},
                                  'observations': results}, ensure_ascii=False, indent=2),
                      encoding='utf-8')
    print(f'{len(results)-len(failures)}/{len(results)} g0/g1 comparisons passed '
          f'({time.monotonic()-start:.1f}s)')
    raise SystemExit(bool(failures) or any(not item['passed'] for item in units) or state.returncode!=0)


if __name__ == '__main__':
    main()
