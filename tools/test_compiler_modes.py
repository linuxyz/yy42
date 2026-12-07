"""Exercise compiler policy overrides, standalone execution, and shared runtime linkage."""
import argparse
import json
import os
from pathlib import Path
import subprocess
import uuid
import tempfile

ROOT=Path(__file__).resolve().parents[1]


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('compiler',nargs='?',type=Path,default=ROOT/'build/g0'/('y1-g0c.exe' if os.name=='nt' else 'y1-g0c'))
    parser.add_argument('--report',type=Path,default=ROOT/'build/reports/compiler-policy.json')
    args=parser.parse_args();compiler=args.compiler.resolve(strict=True)
    folder=Path(tempfile.gettempdir())/('yy42-compiler-policy-'+uuid.uuid4().hex);folder.mkdir()
    cases=[]
    valid='i32[3] a; i32 sum;for(i32 i=0;i<3;i+=1){a[i]=i+1;sum+=a[i];}assert(sum==6);out("ok\\n");'
    narrowing='fn narrow(i64 n)i32{return i32(n);}i32 value=narrow(i64(2147483648));out("ok\\n");'
    readonly='const i32 value=1;value=2;'
    for mode in ['0','1','2','x']:
        cases.append(('valid-'+mode,['-O'+mode],valid,0,'ok\n',''))
        cases.append(('narrow-'+mode,['-O'+mode],narrowing,0 if mode=='x' else 1,'ok\n' if mode=='x' else '','' if mode=='x' else 'overflow'))
        cases.append(('const-'+mode,['-O'+mode,'--emit-c'],readonly,1,'','const'))
    cases.extend([
        ('restore-bounds',['-Ox','--checks=bounds','--fp=strict'],'i32[1] a;while(true){a[4]=1/0;}',1,'','array index out of bounds'),
        ('restore-overflow',['-Ox','--checks=overflow','--fp=strict'],narrowing,1,'','overflow'),
        ('restore-lifetime',['-Ox','--checks=lifetime','--fp=strict'],'i32[*] a=[1];fn at()i32&{return a[0];}fn rhs()i32{a.pop();return 2;}at()=rhs();',1,'','invalidated'),
        ('safe-Ox',['-Ox','--checks=all','--fp=strict'],valid,0,'ok\n',''),
        ('bad-check',['-O2','--checks=unknown'],valid,1,'','unknown check'),
        ('empty-check',['-O2','--checks='],valid,1,'','empty check set'),
        ('restore-negative-shift',['-Ox','--checks=shift','--fp=strict'],'out("before\\n");i32 x=-1;while(true){x<<=0;}',1,'before\n','left shift requires nonnegative value'),
        ('conflicting-fp',['-Ox','--checks=finite'],valid,1,'','finite checks require'),
        ('shared',['-O2','--runtime-linkage=shared'],valid,0,'ok\n',''),
    ])
    observations=[]
    for name,flags,source,status,output,error in cases:
        work=folder/name;work.mkdir();entry=work/'input.y1';entry.write_text(source,encoding='utf-8')
        binary=work/('app.exe' if os.name=='nt' else 'app')
        built=subprocess.run([str(compiler),*flags,str(entry),'-o',str(binary)],capture_output=True,text=True,encoding='utf-8',timeout=120)
        manifest={};manifest_file=Path(str(binary)+'.build.json')
        if manifest_file.exists():manifest=json.loads(manifest_file.read_text(encoding='utf-8'))
        entry.unlink()  # Generated code must run without its Y1 source.
        if built.returncode:
            code=built.returncode;stdout=built.stdout;stderr=built.stderr
        elif '--emit-c' in flags:
            code=0;stdout=built.stdout;stderr=built.stderr
        else:
            ran=subprocess.run([str(binary)],cwd=work,capture_output=True,text=True,encoding='utf-8',timeout=30)
            code=ran.returncode;stdout=ran.stdout;stderr=ran.stderr
        passed=code==status and stdout==output and (not error or error in stderr)
        if name.startswith('valid-'):
            passed &= manifest.get('checks')==(0 if name.endswith('x') else 511)
        if name=='shared':
            passed &= (work/('y1_runtime.dll' if os.name=='nt' else 'liby1_runtime.so')).exists()
        result=dict(case=name,passed=passed,exit=code,stdout=stdout,stderr=stderr,manifest=manifest)
        observations.append(result)
        if not passed:print(json.dumps(result,ensure_ascii=True),flush=True)
    report=args.report;report.parent.mkdir(parents=True,exist_ok=True)
    report.write_text(json.dumps(observations,ensure_ascii=False,indent=2),encoding='utf-8')
    passed=sum(x['passed'] for x in observations);print(f'{passed}/{len(cases)} compiler policy cases passed')
    raise SystemExit(passed!=len(cases))


if __name__=='__main__':main()
