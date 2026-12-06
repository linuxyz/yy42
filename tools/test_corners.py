"""Black-box unit tests for language corner cases, with separate check/run phases."""
from pathlib import Path
import argparse
import concurrent.futures
import hashlib
import json
import os
import subprocess
import tempfile
import time
import uuid

ROOT = Path(__file__).resolve().parents[1]
CASES = ROOT / 'tests/corners'


def collect(level='both', pattern=''):
    result = []
    for path in sorted(CASES.rglob('*')):
        if path.suffix not in ('.y0', '.y1'):
            continue
        data = path.read_bytes()
        metadata = {}
        for line in data.decode('utf-8-sig').splitlines():
            if line.startswith('// test: '):
                metadata = json.loads(line[9:])
                break
        levels = metadata.get('levels', ['y0', 'y1'] if path.suffix == '.y0' else ['y1'])
        for target in levels:
            case_id = path.relative_to(CASES).with_suffix('.'+target).as_posix()
            if level not in ('both', target) or pattern not in case_id:
                continue
            result.append((case_id, path, data, metadata))
    return result


def execute(binary, library, case, directory, timeout):
    case_id, template, source, metadata = case
    work = directory / case_id.replace('/', '_').replace('.', '_')
    work.mkdir()
    entry = work / ('entry'+Path(case_id).suffix)
    entry.write_bytes(source)
    command = [str(binary), '--stdlib', str(library)]
    environment = dict(os.environ)
    environment['YY42_CORNER_CHILD'] = str(binary.resolve())
    environment['PATH'] = str(binary.parent)+os.pathsep+environment.get('PATH', '')
    phases = []

    def call(check):
        arguments = [*command, *(['--check'] if check else []), str(entry)]
        if not check:
            arguments.extend(metadata.get('args', []))
        start = time.monotonic()
        try:
            process = subprocess.run(arguments, cwd=work, env=environment,
                                     input=metadata.get('input', '').encode('utf-8'),
                                     capture_output=True, timeout=metadata.get('timeout', timeout))
            observation = {'phase': 'check' if check else 'run', 'exit': process.returncode,
                           'stdout': process.stdout.decode('utf-8'),
                           'stderr': process.stderr.decode('utf-8'),
                           'seconds': time.monotonic()-start}
        except (subprocess.TimeoutExpired, UnicodeError, OSError) as error:
            observation = {'phase': 'check' if check else 'run', 'exit': None,
                           'stdout': '', 'stderr': str(error), 'harness_error': True,
                           'seconds': time.monotonic()-start}
        phases.append(observation)
        return observation

    expected_phase = metadata.get('phase', 'run')
    checked = call(True)
    failure = ''
    if checked.get('harness_error'):
        failure = 'check process failed'
    elif expected_phase == 'compile':
        if checked['exit'] != 1 or ': error:' not in checked['stderr'] or checked['stdout']:
            failure = 'expected compile error, exit 1, diagnostic and no stdout'
    elif checked['exit'] != 0 or checked['stdout'] or ': error:' in checked['stderr']:
        failure = 'program must pass --check before execution'
    else:
        ran = call(False)
        wanted = metadata.get('stdout', 'before\n' if expected_phase == 'runtime' else 'ok\n')
        if ran.get('harness_error'):
            failure = 'run process failed'
        elif (ran['stdout'] if metadata.get('raw_stdout') else ran['stdout'].replace('\r\n', '\n').replace('\r', '\n')) != wanted:
            failure = f'expected stdout {wanted!r}, got {ran["stdout"]!r}'
        elif expected_phase == 'runtime':
            if ran['exit'] != 1 or ': error:' not in ran['stderr']:
                failure = 'expected runtime error with exit 1 and diagnostic'
        elif ran['exit'] != 0 or ': error:' in ran['stderr']:
            failure = 'expected successful execution'
    if not failure and metadata.get('warning'):
        if not any(': warning:' in item['stderr'] for item in phases):
            failure = 'expected compiler warning'
    if not failure and isinstance(metadata.get('error'), str):
        if metadata['error'] not in phases[-1]['stderr']:
            failure = 'expected diagnostic fragment is missing'
    return {'id': case_id, 'template': template.relative_to(ROOT).as_posix(),
            'source_sha256': hashlib.sha256(source).hexdigest(),
            'expected_phase': expected_phase, 'passed': not failure,
            'failure': failure, 'observations': phases}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('binary', nargs='?', type=Path,
                        default=ROOT/'build/g0'/('y1-g0.exe' if os.name == 'nt' else 'y1-g0'))
    parser.add_argument('--stdlib', type=Path)
    parser.add_argument('--level', choices=('both', 'y0', 'y1'), default='both')
    parser.add_argument('--filter', default='')
    parser.add_argument('--list', action='store_true')
    parser.add_argument('--jobs', type=int, default=4)
    parser.add_argument('--timeout', type=int, default=30)
    parser.add_argument('--report', type=Path, default=ROOT/'build/reports/corner-tests.json')
    args = parser.parse_args()
    if args.jobs < 1 or args.timeout < 1:
        parser.error('--jobs and --timeout must be positive')
    cases = collect(args.level, args.filter)
    if not cases:
        parser.error('No matching corner cases')
    if args.list:
        for case in cases:
            print(case[0])
        return
    binary = args.binary.resolve(strict=True)
    library = (args.stdlib or binary.parent/'lib').resolve(strict=True)
    directory = Path(tempfile.gettempdir())/('yy42-corners-'+uuid.uuid4().hex)
    directory.mkdir()
    with concurrent.futures.ThreadPoolExecutor(max_workers=args.jobs) as pool:
        results = list(pool.map(lambda case: execute(binary, library, case, directory, args.timeout), cases))
    failures = [item for item in results if not item['passed']]
    for item in failures:
        print('FAIL', item['id'], item['failure'])
    summary = {}
    for phase in ('run', 'compile', 'runtime'):
        selected = [item for item in results if item['expected_phase'] == phase]
        summary[phase] = {'total': len(selected), 'passed': sum(item['passed'] for item in selected)}
    report = {'binary': str(binary), 'binary_sha256': hashlib.sha256(binary.read_bytes()).hexdigest(),
              'stdlib': str(library), 'total': len(results), 'passed': len(results)-len(failures),
              'by_phase': summary, 'observations': results}
    args.report.parent.mkdir(parents=True, exist_ok=True)
    args.report.write_text(json.dumps(report, ensure_ascii=False, indent=2), encoding='utf-8')
    print(f'{report["passed"]}/{report["total"]} corner cases passed; phases: {summary}')
    raise SystemExit(bool(failures))


if __name__ == '__main__':
    main()
