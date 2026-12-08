"""Linux n-body comparison against the serial Benchmarks Game Python3 #2."""
import argparse
import json
import os
from pathlib import Path
import platform
import re
import statistics
import subprocess
import sys

from bench_fannkuch import measure, sha256

ROOT = Path(__file__).resolve().parents[1]
REFERENCE = 'https://benchmarksgame-team.pages.debian.net/benchmarksgame/program/nbody-python3-2.html'
KNOWN = {0: '-0.169075164\n-0.169075164\n', 1000: '-0.169075164\n-0.169087605\n'}

def matches(actual, expected):
    return (bool(re.fullmatch(r'-?[0-9]+\.[0-9]{9}\n-?[0-9]+\.[0-9]{9}\n', actual)) and
            all(abs(float(a)-float(b)) <= 1e-8 for a,b in zip(actual.splitlines(), expected.splitlines())))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--g0', type=Path, required=True)
    parser.add_argument('--baseline-g0', type=Path, help='Saved g0 to measure on the same Y1 source')
    parser.add_argument('--node', type=Path, required=True)
    parser.add_argument('--python', type=Path, default=Path(sys.executable))
    parser.add_argument('--directory', type=Path, default=ROOT/'examples/benchmarks')
    parser.add_argument('--sizes', nargs='+', type=int, default=[1000, 10000, 100000])
    parser.add_argument('--check-sizes', nargs='+', type=int, default=[0, 1, 10, 100, 1000])
    parser.add_argument('--warmups', type=int, default=1)
    parser.add_argument('--repeats', type=int, default=5)
    parser.add_argument('--timeout', type=float, default=180)
    parser.add_argument('--g0-memory-mib', type=int, default=2048)
    parser.add_argument('--cpu', type=int)
    parser.add_argument('--report', type=Path, required=True)
    args = parser.parse_args()
    if not hasattr(os, 'wait4') or not hasattr(os, 'sched_setaffinity'):
        parser.error('Linux wait4/CPU affinity required')
    if (args.repeats < 1 or args.warmups < 0 or args.timeout <= 0 or args.g0_memory_mib < 0 or
            any(n < 0 or n > 50000000 for n in args.sizes + args.check_sizes)):
        parser.error('repeats>=1, warmups>=0, timeout>0, sizes in 0..50000000 required')
    allowed = sorted(os.sched_getaffinity(0))
    cpu = allowed[0] if args.cpu is None else args.cpu
    if cpu not in allowed:
        parser.error('CPU outside allowed affinity')
    binaries = {name: path.resolve(strict=True) for name, path in
                [('g0', args.g0), ('python', args.python), ('node', args.node)]}
    sources = {name: args.directory.resolve()/('n-body'+suffix) for name, suffix in
               [('g0', '.y1'), ('python', '.py'), ('node', '.js')]}
    if args.baseline_g0:
        binaries['baseline'] = args.baseline_g0.resolve(strict=True)
        sources['baseline'] = sources['g0']
    commands = {name: [str(binary), *(['-OO'] if name == 'python' else []), str(sources[name])]
                for name, binary in binaries.items()}
    settings = binaries['g0'].parent/'compile-settings.json'
    report = dict(
        benchmark='n-body', reference=REFERENCE, host=platform.node(),
        platform=platform.platform(), cpu=next((line.split(':', 1)[1].strip()
            for line in Path('/proc/cpuinfo').read_text().splitlines()
            if line.startswith('model name')), ''), affinity_cpu=cpu,
        versions={name: subprocess.check_output([str(binary), '--version'], text=True).strip()
                  for name, binary in binaries.items()},
        executable_sha256={name: sha256(binary) for name, binary in binaries.items()},
        source_sha256={name: sha256(source) for name, source in sources.items()},
        runner_sha256=sha256(__file__), measurement_helper_sha256=sha256(Path(__file__).with_name('bench_fannkuch.py')),
        g0_build=json.loads(settings.read_text()) if settings.exists() else None,
        warmups=args.warmups, repeats=args.repeats, timeout_seconds=args.timeout,
        g0_address_space_limit_mib=args.g0_memory_mib,
        methodology=('Serial Python3 #2 kernel, 5 bodies, 10 pairs, dt=0.01. '
                     'Y1 fixed 5x7 f64 matrix with pair indices; Python body/vector lists; '
                     'JS body arrays and Float64Array vectors. Same pair and update order; '
                     'Python energy **0.5 maps to sqrt in Y1/JS. '
                     'Y1 interpreted by g0; Python -OO; Node normal JIT. '
                     'Fresh process per sample, one pinned CPU, rotating execution order; '
                     'wall includes startup, CPU/RSS via wait4; warmup samples excluded. '
                     'Host other workloads not isolated. Energy absolute tolerance 1e-8.'),
        correctness=[], measurements=[], summary=[])
    if args.baseline_g0:
        baseline_settings = binaries['baseline'].parent/'compile-settings.json'
        report['baseline_g0_build'] = json.loads(baseline_settings.read_text()) if baseline_settings.exists() else None
        report['methodology'] += ' Baseline and candidate g0 execute the identical Y1 file in the same rotation.'
    args.report.parent.mkdir(parents=True, exist_ok=True)

    def save():
        args.report.write_text(json.dumps(report, indent=2)+'\n', encoding='utf-8')

    # Python reference first; known official output independently guards shared port mistakes.
    expected = {}
    for n in dict.fromkeys(args.check_sizes + args.sizes):
        sample = measure(commands['python']+[str(n)], cpu, args.timeout)
        sample.update(n=n, implementation='python', phase='reference')
        sample['correct'] = (sample['exit'] == 0 and not sample['timeout'] and
                             matches(sample['stdout'], sample['stdout']) and
                             (n not in KNOWN or matches(sample['stdout'], KNOWN[n])))
        report['correctness'].append(sample)
        save()
        if not sample['correct']:
            raise SystemExit('Python reference failed: '+str(n))
        expected[n] = sample['stdout']
        if n in args.check_sizes:
            for name in ['g0', 'node'] + (['baseline'] if args.baseline_g0 else []):
                check = measure(commands[name]+[str(n)], cpu, args.timeout,
                                args.g0_memory_mib if name in ('g0', 'baseline') else 0)
                check.update(n=n, implementation=name, phase='cross-check')
                check['correct'] = check['exit'] == 0 and matches(check['stdout'], expected[n])
                report['correctness'].append(check)
                save()
                if not check['correct']:
                    raise SystemExit('Cross-check failed: '+name+' '+str(n))
        print('reference/correctness n='+str(n)+' '+expected[n].strip(), flush=True)
    names = (['baseline'] if args.baseline_g0 else []) + ['g0', 'python', 'node']
    for n in args.sizes:
        failed = False
        for iteration in range(-args.warmups, args.repeats):
            offset = iteration % len(names)
            for name in names[offset:]+names[:offset]:
                sample = measure(commands[name]+[str(n)], cpu, args.timeout,
                                 args.g0_memory_mib if name in ('g0', 'baseline') else 0)
                sample.update(n=n, implementation=name, iteration=iteration, warmup=iteration < 0)
                sample['correct'] = sample['exit'] == 0 and matches(sample['stdout'], expected[n])
                report['measurements'].append(sample)
                save()
                print(f'{name} n={n} iteration={iteration}: {sample["wall_seconds"]:.6f}s '
                      f'CPU={sample["cpu_seconds"]:.6f}s RSS={sample["peak_rss_kib"]}KiB '
                      f'correct={sample["correct"]} timeout={sample["timeout"]}', flush=True)
                failed |= not sample['correct']
            if failed:
                break
        if failed:
            continue
        summary = dict(n=n, expected_stdout=expected[n], pair_updates=10*n)
        for name in names:
            samples = [s for s in report['measurements'] if s['n'] == n and
                       s['implementation'] == name and not s['warmup']]
            summary[name] = {key: statistics.median(s[key] for s in samples)
                             for key in ['wall_seconds', 'cpu_seconds', 'peak_rss_kib']}
            summary[name]['wall_min_seconds'] = min(s['wall_seconds'] for s in samples)
            summary[name]['wall_max_seconds'] = max(s['wall_seconds'] for s in samples)
        for other in ['python', 'node']:
            summary['g0_over_'+other+'_wall'] = summary['g0']['wall_seconds']/summary[other]['wall_seconds']
        if args.baseline_g0:
            summary['baseline_over_g0_wall'] = summary['baseline']['wall_seconds']/summary['g0']['wall_seconds']
        report['summary'].append(summary)
        save()
    print(json.dumps(report['summary'], indent=2), flush=True)
    raise SystemExit(any(not s['correct'] for s in report['measurements']))


if __name__ == '__main__':
    main()
