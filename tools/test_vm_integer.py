"""Exercise interpreter integer fast paths against Python arithmetic and an optional saved g0."""
import argparse
import json
import os
from pathlib import Path
import random
import subprocess
import uuid

ROOT=Path(__file__).resolve().parents[1]

def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('binary',nargs='?',type=Path,default=ROOT/'build/g0'/('y1-g0.exe' if os.name=='nt' else 'y1-g0'))
    parser.add_argument('--baseline',type=Path)
    args=parser.parse_args();rng=random.Random(426148)
    lines=[];checks=0
    operations={'+':'add','-':'sub','*':'mul','/':'div','%':'mod','&':'and','|':'or','^':'xor','<<':'shl','>>':'shr',
                '<':'lt','<=':'le','>':'gt','>=':'ge','==':'eq','!=':'ne'}
    for width in (8,16,32,64):
        for signed in (True,False):
            typ=('i' if signed else 'u')+str(width);low=-(1<<(width-1)) if signed else 0;high=(1<<(width-(1 if signed else 0)))-1
            boundaries=[low,low+1,-1 if signed else 0,0,1,high-1,high]
            pairs=[(a,b) for a in boundaries for b in boundaries]+[(rng.randint(low,high),rng.randint(low,high)) for _ in range(48)]
            for op,name in operations.items():
                comparison=op in ['<','<=','>','>=','==','!=']
                result_type='bool' if comparison else typ
                lines.append(f'fn f_{typ}_{name}({typ} a,{typ} b){result_type}{{return a{op}b;}}')
                used_pairs=pairs if op not in ['<<','>>'] else [(a,b) for a in boundaries for b in [0,1,width-1]]
                for a,b in used_pairs:
                    if op in ['/','%']:
                        if not b:continue
                        quotient=abs(a)//abs(b)*(-1 if (a<0)!=(b<0) else 1)
                        result=quotient if op=='/' else a-quotient*b
                    elif op=='<<':
                        if a<0:continue
                        result=a<<b
                    elif op=='>>':result=a>>b
                    else:result=eval('a'+op+'b',{},dict(a=a,b=b))
                    if not comparison and not low<=result<=high:continue
                    expected=('true' if result else 'false') if comparison else f'{typ}({result})'
                    lines.append(f'assert(f_{typ}_{name}({typ}({a}),{typ}({b}))=={expected});');checks+=1
    lines.append('out("ok\\n");')
    failures=[]
    work=ROOT/'build'/('vm-integers-'+uuid.uuid4().hex)
    work.mkdir(parents=True)
    source=Path(work)/'valid.y1';source.write_text('\n'.join(lines),encoding='utf-8')
    binaries=[args.binary.resolve()]+([args.baseline.resolve()] if args.baseline else [])
    for binary in binaries:
        run=subprocess.run([str(binary),str(source)],capture_output=True,text=True,encoding='utf-8',timeout=120)
        if run.returncode or run.stdout!='ok\n':failures.append(dict(binary=str(binary),exit=run.returncode,stderr=run.stderr,stdout=run.stdout))
    invalid=['i8(127)+i8(1)','i8(-128)/i8(-1)','u8(255)+u8(1)','u8(0)-u8(1)',
             'i16(32767)*i16(2)','u16(65535)+u16(1)','i32(2147483647)+i32(1)',
             'i32(-2147483647)-i32(2)','i32(-2147483648)/i32(-1)',
             'u32(4294967295)*u32(4294967295)','u32(0)-u32(1)',
             'i32(1)<<i32(31)','u32(4294967295)<<u32(31)','i32(1)<<i32(32)',
             'i32(1)>>i32(-1)','i32(7)/i32(0)','i32(7)%i32(0)']
    for index,expression in enumerate(invalid):
        case=Path(work)/f'invalid-{index}.y1';case.write_text(f'out("before\\n");\n{expression};\n',encoding='utf-8')
        for binary in binaries:
            run=subprocess.run([str(binary),str(case)],capture_output=True,text=True,encoding='utf-8',timeout=20)
            if run.returncode!=1 or run.stdout!='before\n' or ': error:' not in run.stderr:
                failures.append(dict(binary=str(binary),expression=expression,exit=run.returncode,stdout=run.stdout,stderr=run.stderr))
    report=dict(valid_checks=checks,rejection_cases=len(invalid),binaries=list(map(str,binaries)),failures=failures)
    target=ROOT/'build/reports/vm-integers.json';target.parent.mkdir(parents=True,exist_ok=True);target.write_text(json.dumps(report,indent=2),encoding='utf-8')
    for failure in failures:print(failure)
    print(f'{checks} valid integer checks and {len(invalid)} rejection cases per interpreter; {len(failures)} failures')
    raise SystemExit(bool(failures))

if __name__=='__main__':main()
