"""Check both fannkuch algorithms and factoradic chunk boundaries across runtimes."""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import sys
from bench_fannkuch import EXPECTED

ROOT=Path(__file__).resolve().parents[1]

def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--g0',type=Path,required=True)
    parser.add_argument('--node',type=Path)
    parser.add_argument('--python',type=Path,default=Path(sys.executable))
    parser.add_argument('--directory',type=Path,default=ROOT/'examples/benchmarks')
    parser.add_argument('--report',type=Path,default=ROOT/'build/reports/fannkuch-correctness.json')
    args=parser.parse_args();results=[]
    implementations=[('g0',args.g0.resolve(),'.y1'),('python',args.python.resolve(),'.py')]
    if args.node:implementations.append(('node',args.node.resolve(),'.js'))
    for n in range(1,9):
        checksum,maximum=EXPECTED[n];expected=f'{checksum}\nPfannkuchen({n}) = {maximum}\n'
        for variant in ['baseline','optimized']:
            chunks_list=[1] if variant=='baseline' else [1,2,3,7,720]
            for chunks in chunks_list:
                for implementation,binary,suffix in implementations:
                    source=args.directory.resolve()/('fannkuch-redux'+('-optimized' if variant=='optimized' else '')+suffix)
                    command=[str(binary),*(['-OO'] if implementation=='python' else []),str(source),str(n)]
                    if variant=='optimized':command.append(str(chunks))
                    run=subprocess.run(command,capture_output=True,text=True,encoding='utf-8',timeout=60)
                    results.append(dict(implementation=implementation,n=n,chunks=chunks,variant=variant,
                                        passed=run.returncode==0 and run.stdout==expected,exit=run.returncode,
                                        stdout=run.stdout,stderr=run.stderr,source_sha256=hashlib.sha256(source.read_bytes()).hexdigest()))
    failures=[r for r in results if not r['passed']]
    for failure in failures:print(failure)
    args.report.parent.mkdir(parents=True,exist_ok=True)
    args.report.write_text(json.dumps(dict(total=len(results),passed=len(results)-len(failures),observations=results),indent=2),encoding='utf-8')
    print(f'{len(results)-len(failures)}/{len(results)} fannkuch cross-checks passed')
    raise SystemExit(bool(failures))

if __name__=='__main__':main()
