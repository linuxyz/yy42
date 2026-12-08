"""Compare g1 generations, or direct g0 execution against bootstrap g1."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import platform
import statistics
import subprocess
import time
import tempfile
import uuid

ROOT = Path(__file__).resolve().parents[1]


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    baseline = parser.add_mutually_exclusive_group(required=True)
    baseline.add_argument('--before', type=Path, help='Baseline main.y1')
    baseline.add_argument('--direct-g0', action='store_true', help='Compare direct g0 with --after g1')
    parser.add_argument('--after', type=Path, default=ROOT/'build/g1/main.y1')
    parser.add_argument('--host', type=Path, default=ROOT/'build/g0'/('y1-g0.exe' if os.name == 'nt' else 'y1-g0'))
    parser.add_argument('--iterations', type=int, default=200)
    parser.add_argument('--repeats', type=int, default=3)
    parser.add_argument('--warmups', type=int, default=1)
    parser.add_argument('--timeout', type=int, default=120)
    parser.add_argument('--cpu',type=int,help='Pin runner and child processes to this Linux CPU')
    parser.add_argument('--fannkuch', action='store_true', help='Also compare the Node #5 serial kernel at n=5')
    parser.add_argument('--report', type=Path, default=ROOT/'build/reports/g1-performance.json')
    args = parser.parse_args()
    if args.cpu is not None:
        if not hasattr(os,'sched_setaffinity') or args.cpu not in os.sched_getaffinity(0):
            parser.error('--cpu requires an allowed Linux CPU')
        os.sched_setaffinity(0,{args.cpu})
    if not 1 <= args.iterations <= 10000 or args.repeats < 1 or args.warmups < 0:
        parser.error('invalid iteration/repeat count')
    host = args.host.resolve(strict=True)
    entries = ({'g0': None, 'g1': args.after.resolve(strict=True)} if args.direct_g0 else
               {'before': args.before.resolve(strict=True), 'after': args.after.resolve(strict=True)})
    count = args.iterations
    expected = count*(count-1)//2
    work = Path(tempfile.gettempdir())/('yy42-bench-g1-'+uuid.uuid4().hex)
    work.mkdir(parents=True, exist_ok=True)
    programs = {
        'integer_loop': f'i32 total;for(i32 i=0;i<{count};i+=1){{total+=i;}}assert(total=={expected});out("ok\\n");',
        'array_loop': f'i32[16] a;i32 total;for(i32 i=0;i<{count};i+=1){{a[i%16]=i;total+=a[i%16];}}assert(total=={expected});out("ok\\n");',
    }
    if args.direct_g0:
        programs = {'startup': 'out("ok\\n");', **programs}
    if args.fannkuch:
        programs['fannkuch'] = (ROOT/'examples/benchmarks/fannkuch-redux-optimized.y1').read_text(encoding='utf-8')
    report = dict(platform=platform.platform(), affinity_cpu=args.cpu,host=str(host), host_sha256=digest(host),
                  entries={key: str(value) if value else None for key, value in entries.items()},
                  sources={}, iterations=count, repeats=args.repeats, warmups=args.warmups,
                  methodology='Same g0 executable, fresh processes, alternating order, startup included; median wall time.',
                  measurements=[], summary=[])
    for label, entry in entries.items():
        if entry is None:
            continue
        report['sources'][label] = {str(p.relative_to(entry.parent)): digest(p)
                                   for p in [entry, *sorted((entry.parent/'src').glob('*.y1'))]}
    for name, source in programs.items():
        case = work/(name+'.y1')
        case.write_text(source, encoding='utf-8')
        for iteration in range(-args.warmups, args.repeats):
            order = list(entries) if iteration % 2 == 0 else list(reversed(entries))
            for label in order:
                start = time.perf_counter()
                command = [str(host), *([str(entries[label])] if entries[label] else []),
                           str(case), *(['5'] if name == 'fannkuch' else [])]
                run = subprocess.run(command, cwd=ROOT,
                                     text=True, encoding='utf-8', capture_output=True, timeout=args.timeout)
                elapsed = time.perf_counter()-start
                observation = dict(case=name, generation=label, iteration=iteration, warmup=iteration < 0,
                                   seconds=elapsed, exit=run.returncode, stdout=run.stdout, stderr=run.stderr,
                                   source=source, source_sha256=digest(case))
                report['measurements'].append(observation)
                print(f'{name} {label} iteration={iteration}: {elapsed:.4f}s', flush=True)
                expected_output = '11\nPfannkuchen(5) = 7\n' if name == 'fannkuch' else 'ok\n'
                if run.returncode or run.stdout != expected_output or run.stderr:
                    raise RuntimeError(observation)
        medians = {label: statistics.median(item['seconds'] for item in report['measurements']
                                          if item['case'] == name and item['generation'] == label and not item['warmup'])
                   for label in entries}
        ratio = ({'g1_over_g0': medians['g1']/medians['g0']} if args.direct_g0 else
                 {'speedup': medians['before']/medians['after']})
        report['summary'].append(dict(case=name, **medians, **ratio))
    args.report.parent.mkdir(parents=True, exist_ok=True)
    args.report.write_text(json.dumps(report, indent=2), encoding='utf-8')
    print(json.dumps(report['summary'], indent=2))


if __name__ == '__main__':
    main()
