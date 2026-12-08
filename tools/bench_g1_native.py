"""Compare g0, three C11 modes, QBE native, Python and Node on Linux."""
import argparse
from datetime import datetime, timezone
import json
import os
from pathlib import Path
import platform
import statistics
import subprocess
import sys
import time
import uuid

from bench_fannkuch import EXPECTED, measure, sha256

ROOT = Path(__file__).resolve().parents[1]
CASES = [('fannkuch-redux-optimized', [8, 9]), ('spectral-norm', [100, 300]), ('n-body', [10000, 100000])]


def correct(stem, actual, expected):
    if actual['exit'] != 0 or actual['timeout'] or actual['stderr']:
        return False
    if stem == 'n-body':
        a, b = actual['stdout'].splitlines(), expected.splitlines()
        return len(a) == len(b) == 2 and all(abs(float(x)-float(y)) <= 1e-8 for x, y in zip(a, b))
    return actual['stdout'] == expected


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--node', required=True, type=Path)
    parser.add_argument('--python', type=Path, default=Path(sys.executable))
    parser.add_argument('--cc', default='/usr/bin/cc')
    parser.add_argument('--g0-modes', nargs='+', choices=['0', '1', '2'], default=['0', '1', '2'])
    parser.add_argument('--repeats', type=int, default=5)
    parser.add_argument('--warmups', type=int, default=1)
    parser.add_argument('--cpu', type=int)
    parser.add_argument('--timeout', type=float, default=180)
    parser.add_argument('--report', type=Path, default=ROOT / 'build/reports/benchmarksgame-linux.json')
    args = parser.parse_args()
    if sys.platform != 'linux' or args.repeats < 1 or args.warmups < 0 or args.timeout <= 0:
        parser.error('Linux, repeats >= 1, warmups >= 0 and timeout > 0 required')
    allowed = sorted(os.sched_getaffinity(0))
    cpu = allowed[0] if args.cpu is None else args.cpu
    if cpu not in allowed:
        parser.error('CPU is outside the allowed affinity set')
    if len(set(args.g0_modes)) != len(args.g0_modes):
        parser.error('Duplicate g0 modes')
    node, python = args.node.resolve(strict=True), args.python.resolve(strict=True)
    g0, g0c = ROOT/'build/g0/y1-g0', ROOT/'build/g0/y1-g0c'
    qbe, library = ROOT/'build/tools/qbe-1.3/qbe', ROOT/'build/g0/liby1_runtime.a'
    compiler_sources = [ROOT/'g1/compiler_main.y1', *sorted((ROOT/'g1/compiler').rglob('*')),
                        *sorted((ROOT/'g1/src').glob('*.y1'))]
    report = dict(started_utc=datetime.now(timezone.utc).isoformat(), host=platform.node(),
                  platform=platform.platform(), affinity_cpu=cpu,
                  cpu=next(line.split(':',1)[1].strip() for line in Path('/proc/cpuinfo').read_text().splitlines() if line.startswith('model name')),
                  versions={'python':subprocess.check_output([str(python),'--version'],text=True).strip(),
                            'node':subprocess.check_output([str(node),'--version'],text=True).strip(),
                            'cc':subprocess.check_output([args.cc,'--version'],text=True).splitlines()[0]},
                  binaries={p.name:{'path':str(p),'sha256':sha256(p)} for p in [g0,g0c,qbe,node,python,library]},
                  g1_sources={p.relative_to(ROOT).as_posix():sha256(p) for p in compiler_sources if p.is_file()},
                  runner_sha256=sha256(__file__), repeats=args.repeats, warmups=args.warmups,
                  g0_modes=args.g0_modes, g1_optimization='QBE fixed optimization pipeline; no O0/O1/O2 modes',
                  methodology='One pinned CPU; independent process per sample; excluded warmups; rotating order; median wall includes startup. Native compilation excluded. Python -OO, Node default JIT. All language checks enabled, strict floating point. Other host workloads are not isolated.',
                  comparison_rules={'n-body':'two energy values, absolute tolerance 1e-8', 'others':'exact stdout'},
                  compilation=[], measurements=[], summary=[])
    for name in ['compile-settings.json','generation.json']:
        path=g0.parent/name
        if path.exists(): report[name]=json.loads(path.read_text())
    provenance=qbe.parent/'upstream.json'
    if provenance.exists():report['qbe_upstream']=json.loads(provenance.read_text())
    args.report.parent.mkdir(parents=True,exist_ok=True)
    def save():args.report.write_text(json.dumps(report,ensure_ascii=False,indent=2),encoding='utf-8')
    work=ROOT/'build'/('benchmark-native-'+uuid.uuid4().hex[:10]);work.mkdir()
    report['work_directory']=str(work);save()
    programs=[]
    for stem,sizes in CASES:
        sources={name:ROOT/'examples/benchmarks'/(stem+suffix) for name,suffix in [('y1','.y1'),('python','.py'),('node','.js')]}
        commands={'g0':[str(g0),str(sources['y1'])]}
        builds=[('g0-native-O'+mode,[str(g0c),'-O'+mode,str(sources['y1'])],work/(stem+'-g0-O'+mode)) for mode in args.g0_modes]
        native=work/(stem+'-g1-qbe')
        builds.append(('g1-native-QBE',[str(g0),str(ROOT/'g1/compiler_main.y1'),'--native',str(sources['y1'])],native))
        for name,command,binary in builds:
            command += ['-o',str(binary)]
            if name=='g1-native-QBE':command+=['--qbe',str(qbe),'--cc',args.cc,'--target','amd64_sysv','--runtime-lib',str(library)]
            else:command+=['--cc',args.cc]
            begin=time.perf_counter();compiled=subprocess.run(command,capture_output=True,text=True,timeout=args.timeout)
            record=dict(benchmark=stem,implementation=name,command=command,exit=compiled.returncode,
                        stdout=compiled.stdout,stderr=compiled.stderr,wall_seconds=time.perf_counter()-begin,
                        source_sha256={k:sha256(v) for k,v in sources.items()})
            if compiled.returncode==0:
                record['binary_sha256']=sha256(binary);commands[name]=[str(binary)]
                manifest=Path(str(binary)+'.build.json')
                if manifest.exists():record['manifest']=json.loads(manifest.read_text())
            report['compilation'].append(record);save()
            if compiled.returncode:
                raise RuntimeError('Compilation failed: '+name+' '+stem+'\n'+compiled.stderr)
            print('BUILT '+stem+' '+name,flush=True)
        commands.update(python=[str(python),'-OO',str(sources['python'])],node=[str(node),str(sources['node'])])
        programs.append((stem,sizes,commands))
    print('All builds completed; starting correctness and measurement runs.',flush=True)
    for stem,sizes,commands in programs:
        for n in sizes:
            reference=measure(commands['python']+[str(n)],cpu,args.timeout)
            assert reference['exit']==0 and not reference['timeout'] and not reference['stderr'],reference
            expected=reference['stdout']
            if stem.startswith('fannkuch'):
                checksum,flips=EXPECTED[n];assert expected==f'{checksum}\nPfannkuchen({n}) = {flips}\n'
            if stem=='spectral-norm' and n==100:assert expected=='1.274219991\n'
            names=list(commands)
            for iteration in range(-args.warmups,args.repeats):
                offset=iteration%len(names)
                for name in names[offset:]+names[:offset]:
                    sample=measure(commands[name]+[str(n)],cpu,args.timeout,2048 if name=='g0' else 0)
                    sample.update(benchmark=stem,n=n,implementation=name,iteration=iteration,warmup=iteration<0)
                    sample['correct']=correct(stem,sample,expected);report['measurements'].append(sample);save()
                    if not sample['correct']:raise AssertionError(sample)
                    print(f'{stem} n={n} {name} iteration={iteration}: {sample["wall_seconds"]:.6f}s',flush=True)
            row=dict(benchmark=stem,n=n,expected_stdout=expected,implementations={})
            for name in commands:
                samples=[s for s in report['measurements'] if s['benchmark']==stem and s['n']==n and s['implementation']==name and not s['warmup']]
                wall=[s['wall_seconds'] for s in samples]
                row['implementations'][name]=dict(median_wall_seconds=statistics.median(wall),
                    min_wall_seconds=min(wall),max_wall_seconds=max(wall),
                    median_cpu_seconds=statistics.median(s['cpu_seconds'] for s in samples),
                    peak_rss_kib=max(s['peak_rss_kib'] for s in samples))
            report['summary'].append(row);save()
    report['finished_utc']=datetime.now(timezone.utc).isoformat();save()
    print(json.dumps(report['summary'],indent=2),flush=True)


if __name__=='__main__':
    main()
