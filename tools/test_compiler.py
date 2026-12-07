"""Compile Y0/Y1 to C11 and compare native results and diagnostics with g0."""
import argparse
import concurrent.futures
import hashlib
import json
import os
from pathlib import Path
import subprocess
import shutil
import time
import uuid
import tempfile

ROOT=Path(__file__).resolve().parents[1]


def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('compiler',nargs='?',type=Path,default=ROOT/'build/g0'/('y1-g0c.exe' if os.name=='nt' else 'y1-g0c'))
    p.add_argument('--all',action='store_true')
    p.add_argument('--corners',action='store_true')
    p.add_argument('--filter',default='')
    p.add_argument('--level',choices=['y0','y1','both'],default='y1',help='Language level for corner templates')
    p.add_argument('--modes',nargs='+',choices=['0','1','2','x'],default=['1'])
    p.add_argument('--jobs',type=int,default=3)
    p.add_argument('--timeout',type=int,default=120)
    p.add_argument('--report',type=Path,default=ROOT/'build/reports/compiler.json')
    a=p.parse_args();compiler=a.compiler.resolve(strict=True)
    work=Path(tempfile.gettempdir())/('yy42-compiler-tests-'+uuid.uuid4().hex);work.mkdir()
    environment=dict(os.environ);environment['PATH']=str(compiler.parent)+os.pathsep+environment.get('PATH','')
    interpreter=compiler.parent/('y1-g0.exe' if os.name=='nt' else 'y1-g0')
    environment['YY42_CORNER_CHILD']=str(interpreter)
    sources=list((ROOT/'tests/corners/position_returns').glob('*.y0'))
    sources+=list((ROOT/'g1/tests/programs').glob('*.y1'))
    sources+=[ROOT/'examples/algorithms/classic/quick_sort.y1',ROOT/'tests/cases/native_abi.y1',ROOT/'tests/cases/native_release.y1']
    if a.all:
        sources+=list((ROOT/'tests/cases').rglob('*.y[01]'))
        sources+=list((ROOT/'examples/algorithms').rglob('*.y1'))
        sources+=list((ROOT/'examples/language').glob('*.y1'))
    if a.corners:sources+=list((ROOT/'tests/corners').rglob('*.y[01]'))
    sources=sorted(set(s for s in sources if a.filter in s.relative_to(ROOT).as_posix()))
    observations=[]

    def run(item):
        index,source,mode,level=item;data=source.read_bytes();metadata={}
        for line in data.decode('utf-8-sig').splitlines():
            if line.startswith('// test: '):metadata=json.loads(line[9:]);break
        if metadata.get('g0_error'):metadata['error']=metadata['g0_error']
        # Unchecked mode only promises valid executions.
        if mode=='x' and (metadata.get('phase')=='runtime' or metadata.get('error') and metadata.get('phase')!='compile'):
            return dict(file=source.relative_to(ROOT).as_posix(),mode=mode,skipped=True,passed=True)
        folder=work/str(index);folder.mkdir();binary=folder/('program.exe' if os.name=='nt' else 'program')
        if b'y1_native_fixture' in data:
            fixture=compiler.parent/('y1_native_fixture.dll' if os.name=='nt' else 'liby1_native_fixture.so')
            if fixture.exists():shutil.copy2(fixture,folder/fixture.name)
        entry=source
        if level:
            entry=folder/('entry.'+level);entry.write_bytes(data)
        phase=metadata.get('phase','run');compile_only=phase=='compile'
        command=[str(compiler),'-O'+mode,*(['--emit-c'] if compile_only else []),str(entry),'-o',str(binary)]
        start=time.monotonic();result=dict(file=source.relative_to(ROOT).as_posix(),mode=mode,level=level,sha256=hashlib.sha256(data).hexdigest(),passed=False)
        try:
            compiled=subprocess.run(command,cwd=folder,env=environment,capture_output=True,text=True,encoding='utf-8',timeout=a.timeout)
            result['compile']=dict(exit=compiled.returncode,stdout=compiled.stdout,stderr=compiled.stderr)
            if compile_only:
                result['passed']=compiled.returncode==1 and ': error:' in compiled.stderr and not compiled.stdout
                if metadata.get('error'):result['passed'] &= metadata['error'] in compiled.stderr
            elif compiled.returncode:
                # Existing negative cases may specify only an expected diagnostic.
                if metadata.get('error') and phase!='runtime' and metadata['error'] in compiled.stderr:
                    checked=subprocess.run([str(interpreter),'--check',str(entry)],cwd=folder,env=environment,capture_output=True,text=True,encoding='utf-8',timeout=a.timeout)
                    result['passed']=checked.returncode==1 and metadata['error'] in checked.stderr
            else:
                executed=subprocess.run([str(binary),*metadata.get('args',[])],cwd=folder,env=environment,
                                        input=metadata.get('input','').encode('utf-8'),capture_output=True,timeout=metadata.get('timeout',a.timeout))
                stdout=executed.stdout.decode('utf-8');stderr=executed.stderr.decode('utf-8')
                if not metadata.get('raw_stdout'):stdout=stdout.replace('\r\n','\n').replace('\r','\n')
                result['run']=dict(exit=executed.returncode,stdout=stdout,stderr=stderr)
                if phase=='runtime':
                    result['passed']=executed.returncode==1 and ': error:' in stderr and stdout==metadata.get('stdout','before\n')
                elif metadata.get('error'):
                    result['passed']=executed.returncode==1 and metadata['error'] in stderr
                else:
                    result['passed']=executed.returncode==0 and stdout==metadata.get('stdout','ok\n')
            if metadata.get('warning') and ': warning:' not in compiled.stderr:result['passed']=False
        except Exception as failure:result['harness_error']=type(failure).__name__+': '+str(failure)
        result['seconds']=time.monotonic()-start
        if not result['passed']:print('FAIL',result['file'],mode,json.dumps(result,ensure_ascii=True),flush=True)
        return result

    variants=[]
    for source in sources:
        levels=[None]
        if (ROOT/'tests/corners') in source.parents:
            metadata={}
            for line in source.read_text(encoding='utf-8-sig').splitlines():
                if line.startswith('// test: '):metadata=json.loads(line[9:]);break
            levels=metadata.get('levels',['y0','y1'] if source.suffix=='.y0' else ['y1'])
            levels=[level for level in levels if a.level in ['both',level]]
        variants.extend((source,mode,level) for level in levels for mode in a.modes)
    jobs=[(i,*variant) for i,variant in enumerate(variants)]
    if not jobs:p.error('no matching programs')
    with concurrent.futures.ThreadPoolExecutor(max_workers=a.jobs) as pool:
        for result in pool.map(run,jobs):
            observations.append(result)
            if len(observations)%25==0:print(f'{len(observations)}/{len(jobs)} native cases completed',flush=True)
    failures=[x for x in observations if not x['passed']]
    report=dict(compiler=str(compiler),compiler_sha256=hashlib.sha256(compiler.read_bytes()).hexdigest(),
                total=len(observations),passed=len(observations)-len(failures),skipped=sum(x.get('skipped',False) for x in observations),observations=observations)
    a.report.parent.mkdir(parents=True,exist_ok=True);a.report.write_text(json.dumps(report,ensure_ascii=False,indent=2),encoding='utf-8')
    print(f"{report['passed']}/{report['total']} native cases passed ({report['skipped']} skipped)")
    raise SystemExit(bool(failures))


if __name__=='__main__':main()
