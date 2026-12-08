"""Linux fannkuch comparison: Y1 interpreter, native C11, Node.js and system Python."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import platform
import statistics
import subprocess
import tempfile

from bench_fannkuch import EXPECTED, ROOT, measure, sha256


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--sdk', type=Path, default=ROOT/'build/g0')
    parser.add_argument('--node', type=Path, required=True)
    parser.add_argument('--python', type=Path, default=Path('/usr/bin/python3'))
    parser.add_argument('--directory', type=Path, default=ROOT/'examples/benchmarks')
    parser.add_argument('--sizes', nargs='+', type=int, default=[9, 10])
    parser.add_argument('--repeats', type=int, default=5)
    parser.add_argument('--warmups', type=int, default=1)
    parser.add_argument('--cpu', type=int)
    parser.add_argument('--timeout', type=float, default=120)
    parser.add_argument('--report', type=Path, required=True)
    args = parser.parse_args()
    if not hasattr(os, 'wait4') or not hasattr(os, 'sched_setaffinity'):
        parser.error('Linux required')
    allowed = sorted(os.sched_getaffinity(0))
    cpu = allowed[0] if args.cpu is None else args.cpu
    if cpu not in allowed or args.repeats < 1 or args.warmups < 0 or any(n not in EXPECTED for n in args.sizes):
        parser.error('Invalid CPU, repeat count or input size')
    sdk = args.sdk.resolve(strict=True)
    directory = args.directory.resolve(strict=True)
    node = args.node.resolve(strict=True)
    python = args.python.resolve(strict=True)
    sources = {suffix: directory/('fannkuch-redux-optimized.'+suffix) for suffix in ['y1', 'js', 'py']}
    cpu_name = next((line.split(':', 1)[1].strip() for line in Path('/proc/cpuinfo').read_text().splitlines() if line.startswith('model name')), '')
    report = dict(host=platform.node(), platform=platform.platform(), cpu=cpu_name, affinity_cpu=cpu,
                  sdk=str(sdk), node=str(node), python=str(python), repeats=args.repeats, warmups=args.warmups,
                  node_version=subprocess.check_output([str(node), '--version'], text=True).strip(),
                  python_version=subprocess.check_output([str(python), '--version'], text=True).strip(),
                  g0_version=subprocess.check_output([str(sdk/'y1-g0'), '--version'], text=True).strip(),
                  g0c_version=subprocess.check_output([str(sdk/'y1-g0c'), '--version'], text=True).strip(),
                  source_sha256={key: sha256(value) for key, value in sources.items()},
                  sdk_sha256={name: sha256(sdk/name) for name in ['y1-g0', 'y1-g0c', 'liby1_native.a', 'liby1_runtime.a']},
                  runner_sha256=hashlib.sha256(Path(__file__).read_bytes()).hexdigest(),
                  load_before=os.getloadavg(), measurements=[], summary=[],
                  methodology='Node #5 serial kernel, chunks=1; fresh processes pinned to one CPU; rotating order; startup included; Node JIT enabled; Python -OO; native compilation excluded.')
    settings = sdk/'compile-settings.json'
    if settings.exists():
        report['g0_build'] = json.loads(settings.read_text())
    args.report.parent.mkdir(parents=True, exist_ok=True)

    def save():
        args.report.write_text(json.dumps(report, ensure_ascii=False, indent=2), encoding='utf-8')

    with tempfile.TemporaryDirectory(prefix='yy42-native-comparison-') as temporary:
        folder = Path(temporary)
        commands = {'g0': [str(sdk/'y1-g0'), str(sources['y1'])]}
        for mode in ['2', 'x']:
            binary = folder/('fannkuch-O'+mode)
            subprocess.run([str(sdk/'y1-g0c'), '-O'+mode, str(sources['y1']), '-o', str(binary)], check=True)
            commands['native-O'+mode] = [str(binary)]
        commands['node'] = [str(node), str(sources['js'])]
        commands['python'] = [str(python), '-OO', str(sources['py'])]
        names = list(commands)
        for n in args.sizes:
            checksum, maximum = EXPECTED[n]
            expected = f'{checksum}\nPfannkuchen({n}) = {maximum}\n'
            for iteration in range(-args.warmups, args.repeats):
                offset = iteration % len(names)
                for name in names[offset:]+names[:offset]:
                    sample = measure(commands[name]+[str(n), '1'], cpu, args.timeout)
                    sample.update(n=n, implementation=name, iteration=iteration, warmup=iteration < 0)
                    sample['correct'] = sample['exit'] == 0 and sample['stdout'] == expected and not sample['stderr']
                    report['measurements'].append(sample)
                    save()
                    print(f'{name} n={n} iteration={iteration}: {sample["wall_seconds"]:.6f}s CPU={sample["cpu_seconds"]:.6f}s correct={sample["correct"]}', flush=True)
                    if not sample['correct']:
                        raise SystemExit('Benchmark output mismatch; see report')
            row = {'n': n}
            for name in names:
                samples = [s for s in report['measurements'] if s['n'] == n and s['implementation'] == name and not s['warmup']]
                row[name] = {key: statistics.median(s[key] for s in samples) for key in ['wall_seconds', 'cpu_seconds', 'peak_rss_kib']}
            report['summary'].append(row)
            save()
    report['load_after'] = os.getloadavg()
    save()
    print(json.dumps(report['summary'], indent=2), flush=True)


if __name__ == '__main__':
    main()
