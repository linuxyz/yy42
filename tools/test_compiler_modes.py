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
    lowering = """struct Record { i8 first; i32 aligned; }
const u64 bytes=sizeof(Record[2]);
assert(bytes==16u64);
i32 calls;
fn key()i64{calls+=1;return -9i64;}
const i32 label=8;
switch(key()){case -label-1: assert(calls==1); default: assert(false);}
switch(18446744073709551615u64){case 18446744073709551615u64: ; default: assert(false);}
switch(u128(1)<<80){case u128(1)<<80: ; default: assert(false);}
switch(i128(-1)){case -1i128: ; default: assert(false);}
switch(''){case '': ; default: assert(false);}
switch(true){case false: assert(false); default: ;}
i32 total;
for(i32 i=0;i<4;i+=1){
    switch(i){case 1: continue;case 3: break;default: total+=i;}
    total+=10;
}
assert(total==22);
out("ok\\n");
"""
    for mode in ['0','1','2','x']:
        cases.append(('valid-'+mode,['-O'+mode],valid,0,'ok\n',''))
        cases.append(('narrow-'+mode,['-O'+mode],narrowing,0 if mode=='x' else 1,'ok\n' if mode=='x' else '','' if mode=='x' else 'overflow'))
        cases.append(('const-'+mode,['-O'+mode],readonly,1,'','const'))
    cases.extend([
        ('emit',['--emit-c'],valid,0,'',''),
        ('emit-lowering',['--emit-c'],lowering,0,'',''),
        ('native-lowering',['-O0'],lowering,0,'ok\n',''),
        ('emit-const',['--emit-c'],readonly,1,'','const'),
        ('emit-O0',['--emit-c','-O0'],valid,1,'','native build option'),
        ('emit-Ox',['-Ox','--emit-c'],valid,1,'','native build option'),
        ('emit-checks',['--checks=none','--emit-c'],valid,1,'','native build option'),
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
        if name=='emit':
            passed &= bool(manifest) and manifest['optimization'] is None and manifest['checks']==511 and manifest['floating_point']=='strict'
        if name=='emit-lowering' and manifest:
            generated = '\n'.join(Path(path).read_text(encoding='utf-8') for path in manifest['sources'])
            passed &= all(fragment in generated for fragment in
                          ['#line 1 ', 'input.y1"', 'switch(selector.character)', 'switch(selector.integer.negative',
                           'case UINT64_C(18446744073709551615)', 'y_int_compare(selector.integer'])
            passed &= all(fragment not in generated for fragment in
                          ['->literal_value=', '->constant=', '->dimensions.data', '->arms.data', 'y_layout('])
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
