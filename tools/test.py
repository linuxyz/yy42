"""Black-box conformance and independent Y1 algorithm examples."""
from pathlib import Path
import argparse
import concurrent.futures
import json
import os
import tempfile
import uuid
import subprocess
import time

ROOT = Path(__file__).resolve().parents[1]

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('binary',nargs='?',default=str(ROOT/'build/g0'/('y1-g0.exe' if os.name=='nt' else 'y1-g0')))
    ap.add_argument('--filter',default='')
    ap.add_argument('--report',type=Path,default=ROOT/'build/reports/g0-tests.json')
    ap.add_argument('--check-only',action='store_true')
    ap.add_argument('--stdlib',type=Path)
    args = ap.parse_args()
    binary = str(Path(args.binary).resolve())
    cases = sorted((ROOT/'tests/cases').rglob('*.y[01]')) + sorted((ROOT/'examples/algorithms').rglob('*.y1')) + sorted((ROOT/'examples/language').rglob('*.y1')) + sorted((ROOT/'examples/benchmarks').glob('*.y1'))
    cases = [p for p in cases if args.filter in p.relative_to(ROOT).as_posix()]
    if not cases: raise SystemExit('No matching test cases')
    work = Path(tempfile.gettempdir())/('yy42-tests-'+uuid.uuid4().hex)
    work.mkdir()
    library=args.stdlib or Path(binary).parent/'lib'
    observations={}
    def run(case):
        source=case.read_text(encoding='utf-8-sig')
        metadata={}
        for line in source.splitlines():
            if line.startswith('// test: '):
                metadata=json.loads(line[len('// test: '):]);break
        expected_error=metadata.get('error')
        check=args.check_only or metadata.get('phase')=='compile'
        cmd=[binary,'--stdlib',str(library),*(['--check'] if check else []),str(case)]
        cmd += metadata.get('args',[])
        case_work=work/case.stem
        case_work.mkdir(exist_ok=True)
        env=os.environ.copy()
        env['PATH']=str(Path(binary).parent)+os.pathsep+env.get('PATH','')
        try:
            p=subprocess.run(cmd,input=metadata.get('input',''),capture_output=True,text=True,encoding='utf-8',cwd=case_work,env=env,timeout=metadata.get('timeout',20))
        except Exception as e:
            return str(case.relative_to(ROOT)),str(e)
        observations[case.relative_to(ROOT).as_posix()]={'exit':p.returncode,'stdout':p.stdout,'stderr':p.stderr}
        if expected_error:
            if p.returncode==0 or expected_error not in p.stderr:
                return str(case.relative_to(ROOT)),f'expected error {expected_error!r}; exit={p.returncode}; stderr={p.stderr!r}'
        else:
            expected='' if check else metadata.get('stdout','ok\n')
            if p.returncode or p.stdout!=expected:
                return str(case.relative_to(ROOT)),f'exit={p.returncode}; stdout={p.stdout!r}; expected={expected!r}; stderr={p.stderr!r}'
        return str(case.relative_to(ROOT)),None
    start=time.monotonic()
    with concurrent.futures.ThreadPoolExecutor(max_workers=4) as pool:
        results=list(pool.map(run,cases))
    failures=[r for r in results if r[1]]
    for name,error in failures:print('FAIL',name,'\n ',error)
    print(f'{len(results)-len(failures)}/{len(results)} passed ({time.monotonic()-start:.1f}s)')
    report={'binary':binary,'stdlib':str(library),'observations':observations,'total':len(results),'passed':len(results)-len(failures),'failures':[{'file':n,'detail':e} for n,e in failures]}
    args.report.parent.mkdir(parents=True,exist_ok=True)
    args.report.write_text(json.dumps(report,ensure_ascii=False,indent=2),encoding='utf-8')
    raise SystemExit(bool(failures))

if __name__=='__main__':main()
