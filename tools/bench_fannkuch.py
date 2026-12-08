"""Linux process benchmark: validate outputs, pin one CPU, measure wall/CPU/peak RSS."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import platform
import signal
import statistics
import sys
import subprocess
import tempfile
import time

ROOT = Path(__file__).resolve().parents[1]
EXPECTED = {1: (0, 0), 2: (-1, 1), 3: (2, 2), 4: (4, 4), 5: (11, 7),
            6: (49, 10), 7: (228, 16), 8: (1616, 22), 9: (8629, 30),
            10: (73196, 38), 11: (556355, 51), 12: (3968050, 65)}


def sha256(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def measure(command, cpu, timeout, memory_mib=0):
    import resource
    expired = False
    def setup():
        os.sched_setaffinity(0, {cpu})
        if memory_mib:
            limit = memory_mib * 1024 * 1024
            resource.setrlimit(resource.RLIMIT_AS, (limit, limit))
    with tempfile.TemporaryFile() as output, tempfile.TemporaryFile() as error:
        start = time.perf_counter()
        process = subprocess.Popen(command, stdout=output, stderr=error, preexec_fn=setup)
        def alarm(signum, frame):
            nonlocal expired
            expired = True
            try:
                process.kill()
            except ProcessLookupError:
                pass
        previous = signal.signal(signal.SIGALRM, alarm)
        signal.setitimer(signal.ITIMER_REAL, timeout)
        try:
            _, status, usage = os.wait4(process.pid, 0)
        finally:
            signal.setitimer(signal.ITIMER_REAL, 0)
            signal.signal(signal.SIGALRM, previous)
        wall = time.perf_counter() - start
        process.returncode = os.waitstatus_to_exitcode(status)
        output.seek(0); error.seek(0)
        return dict(command=command, exit=process.returncode, timeout=expired,
                    wall_seconds=wall, cpu_seconds=usage.ru_utime+usage.ru_stime,
                    peak_rss_kib=usage.ru_maxrss,
                    stdout=output.read().decode('utf-8', 'replace'),
                    stderr=error.read().decode('utf-8', 'replace'))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--g0', type=Path, default=ROOT/'build/g0/y1-g0')
    parser.add_argument('--baseline-g0', type=Path, help='Saved g0 measured on the same Y1 source')
    parser.add_argument('--node', type=Path)
    parser.add_argument('--python', type=Path, default=Path(sys.executable))
    parser.add_argument('--implementations', nargs='+', choices=['g0','node','python'], default=['g0','node','python'])
    parser.add_argument('--variant', choices=['baseline','optimized'], default='baseline')
    parser.add_argument('--chunks', type=int, default=1)
    parser.add_argument('--sizes', type=int, nargs='+', default=[6, 7, 8])
    parser.add_argument('--repeats', type=int, default=5)
    parser.add_argument('--warmups', type=int, default=1)
    parser.add_argument('--timeout', type=float, default=120)
    parser.add_argument('--cpu', type=int)
    parser.add_argument('--g0-memory-mib', type=int, default=2048)
    parser.add_argument('--directory', type=Path, default=ROOT/'examples/benchmarks')
    parser.add_argument('--report', type=Path, default=ROOT/'build/reports/fannkuch-linux.json')
    args = parser.parse_args()
    implementations = (['baseline'] if args.baseline_g0 else []) + args.implementations
    if not hasattr(os, 'wait4') or not hasattr(os, 'sched_setaffinity'):
        parser.error('This measurement runner requires Linux')
    if args.repeats < 1 or args.warmups < 0 or any(n not in EXPECTED for n in args.sizes):
        parser.error('repeats>=1, warmups>=0, and sizes in 1..12 required')
    allowed = sorted(os.sched_getaffinity(0)); cpu = allowed[0] if args.cpu is None else args.cpu
    if cpu not in allowed:
        parser.error('CPU is outside the allowed affinity set')
    g0=args.g0.resolve(strict=True) if 'g0' in args.implementations else None
    baseline=args.baseline_g0.resolve(strict=True) if args.baseline_g0 else None
    if 'node' in args.implementations and args.node is None:
        parser.error('--node is required when selecting node')
    node=args.node.resolve(strict=True) if 'node' in args.implementations else None
    python=args.python.resolve(strict=True) if 'python' in args.implementations else None
    stem='fannkuch-redux'+('-optimized' if args.variant=='optimized' else '')
    y1=args.directory.resolve()/(stem+'.y1'); js=args.directory.resolve()/(stem+'.js')
    py=args.directory.resolve()/(stem+'.py')
    flags=g0.parent/'compile-settings.json' if g0 else Path('/nonexistent')
    cpu_info = next((line.split(':', 1)[1].strip() for line in Path('/proc/cpuinfo').read_text().splitlines()
                     if line.startswith('model name')), '')
    report=dict(variant=args.variant,chunks=args.chunks,host=platform.node(),platform=platform.platform(),cpu=cpu_info,affinity_cpu=cpu,
                node_version=subprocess.check_output([str(node),'--version'],text=True).strip() if node else None,
                python_version=subprocess.check_output([str(python),'--version'],text=True).strip() if python else None,
                g0=str(g0),g0_sha256=sha256(g0) if g0 else None,node_sha256=sha256(node) if node else None,
                python_path=str(python),runner_sha256=sha256(__file__),
                source_sha256={name:sha256(path) for name,path in [('baseline',y1),('g0',y1),('node',js),('python',py)] if name in implementations},
                g0_build=json.loads(flags.read_text()) if flags.exists() else None,
                repeats=args.repeats,warmups=args.warmups,timeout_seconds=args.timeout,
                g0_address_space_limit_mib=args.g0_memory_mib,
                methodology='Fresh single-process invocations, same CPU, alternating order; wall time includes startup; Node JIT enabled; no in-process warmup. Peak RSS via wait4.',
                measurements=[],summary=[])
    if baseline:
        baseline_flags=baseline.parent/'compile-settings.json'
        report.update(baseline_g0=str(baseline),baseline_g0_sha256=sha256(baseline),
                      baseline_g0_build=json.loads(baseline_flags.read_text()) if baseline_flags.exists() else None)
    args.report.parent.mkdir(parents=True,exist_ok=True)
    def save():
        args.report.write_text(json.dumps(report,ensure_ascii=False,indent=2),encoding='utf-8')
    for n in args.sizes:
        checksum, flips=EXPECTED[n]; expected=f'{checksum}\nPfannkuchen({n}) = {flips}\n'
        failed=False
        for iteration in range(-args.warmups,args.repeats):
            offset=iteration%len(implementations)
            order=implementations[offset:]+implementations[:offset]
            for implementation in order:
                command={'baseline':[str(baseline),str(y1),str(n)],'g0':[str(g0),str(y1),str(n)],'node':[str(node),str(js),str(n)],'python':[str(python),'-OO',str(py),str(n)]}[implementation]
                if args.variant=='optimized': command.append(str(args.chunks))
                sample=measure(command,cpu,args.timeout,args.g0_memory_mib if implementation in ('g0','baseline') else 0)
                sample.update(n=n,implementation=implementation,iteration=iteration,warmup=iteration<0)
                sample['correct']=sample['exit']==0 and sample['stdout']==expected
                report['measurements'].append(sample);save()
                print(f'{implementation} n={n} iteration={iteration}: {sample["wall_seconds"]:.6f}s '
                      f'{sample["peak_rss_kib"]}KiB correct={sample["correct"]}',flush=True)
                if not sample['correct']:
                    failed=True
            if failed:
                break
        if failed:
            continue
        summary={'n':n,'permutations':__import__('math').factorial(n)}
        for implementation in implementations:
            selected=[s for s in report['measurements'] if s['n']==n and s['implementation']==implementation and not s['warmup']]
            summary[implementation]={key:statistics.median(s[key] for s in selected)
                                     for key in ['wall_seconds','cpu_seconds','peak_rss_kib']}
        for comparison in ['node','python']:
            if 'g0' in summary and comparison in summary:
                summary['g0_over_'+comparison+'_wall']=summary['g0']['wall_seconds']/summary[comparison]['wall_seconds']
        if 'baseline' in summary and 'g0' in summary:
            summary['baseline_over_g0_wall']=summary['baseline']['wall_seconds']/summary['g0']['wall_seconds']
        report['summary'].append(summary);save()
    save()
    print(json.dumps(report['summary'],indent=2),flush=True)
    if any(not sample['correct'] for sample in report['measurements']):
        raise SystemExit(1)


if __name__=='__main__':
    main()
