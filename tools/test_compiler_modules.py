"""Verify per-module C11 output, public interfaces, mangling and import execution."""
import argparse
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import uuid
import tempfile

ROOT=Path(__file__).resolve().parents[1]


def escape(text):
    return ''.join(chr(c) if 48<=c<=57 or 65<=c<=90 or 97<=c<=122 else f'_{c:02X}' for c in text.encode('utf-8'))


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('compiler',nargs='?',type=Path,default=ROOT/'build/g0'/('y1-g0c.exe' if os.name=='nt' else 'y1-g0c'))
    parser.add_argument('--report',type=Path,default=ROOT/'build/reports/compiler-modules.json')
    args=parser.parse_args();compiler=args.compiler.resolve(strict=True);sdk=compiler.parent
    work=Path(tempfile.gettempdir())/('yy42-compiler-modules-'+uuid.uuid4().hex);work.mkdir()
    source=work/'source';source.mkdir()
    files={
        'app.y1':'''out("A");
if(false){import ./lazy;}
import "./math x-测" as util;
import ./left/mod as left;
import ./right/mod as right;
import ./left/../left/mod as again;
util.trigger();
assert(left.value==11 && right.value==22 && again.value==11);
assert(util.twice(21)==42 && util.counter==1);
assert(util.pick(i32(1))==32 && util.pick(i64(1))==64);
assert(util.a_b()==1 && util.a_5Fb()==2 && util.restrict()==3 && util.add(4)==5);
assert(util.计数==7 && util.加(4)==5);
assert(util.take(3)==3);
i32 numeric_total;
while(numeric_total<42){numeric_total=util.add(numeric_total);}
assert(numeric_total==42);
i32[1] fixed_values=[10];
i32[*] dynamic_values=[11];
while(numeric_total<63){numeric_total+=util.fixed_head(fixed_values)+util.view_head(dynamic_values);}
assert(numeric_total==63);
out("Z\\n");
''',
        'math x-测.y1':'''out("U");
i32 counter;
i32 计数=7;
i32 _secret=9;
struct Box { i32 value; }
struct _Hidden { i32 value; }
import sys/fs as localfs;
fn makeHidden()_Hidden{return _Hidden{value:1};}
fn take(_Hidden value)i32{return value.value;}
fn take(i32 value)i32{return value;}
assert(take(makeHidden())==1);
fn twice(i32 x)i32{counter+=1;return x*2;}
fn pick(i32 x)i32{return 32;}
fn pick(i64 x)i32{return 64;}
fn a_b()i32{return 1;}
fn a_5Fb()i32{return 2;}
fn restrict()i32{return 3;}
fn add(i32 x)i32{return x+1;}
fn fixed_head(const i32[1] items)i32{return items[0];}
fn view_head(const i32[] items)i32{return items[0];}
fn 加(i32 x)i32{return x+1;}
fn _hidden()i32{return _secret;}
fn trigger(){import ./nested;}
''',
        'left/mod.y1':'i32 value=11;out("L");',
        'right/mod.y1':'i32 value=22;out("R");',
        'nested.y1':'out("N");',
        'lazy.y1':'out("WRONG");',
    }
    for name,text in files.items():
        path=source/name;path.parent.mkdir(parents=True,exist_ok=True);path.write_text('// coding: utf-8\n'+text,encoding='utf-8')
    checks=[]

    def check(name,condition):
        if not condition:raise AssertionError(name)
        checks.append(name)

    def run(command,expected=0):
        result=subprocess.run(list(map(str,command)),capture_output=True,text=True,encoding='utf-8',timeout=180)
        if result.returncode!=expected:raise AssertionError(dict(command=list(map(str,command)),exit=result.returncode,stdout=result.stdout,stderr=result.stderr))
        return result

    native=work/('app.exe' if os.name=='nt' else 'app')
    run([compiler,'-O2','--keep-c',source/'app.y1','-o',native])
    result=run([native]);check('ordered imports, alias deduplication and lazy imports',result.stdout=='AULRNZ\n' and not result.stderr)
    data=json.loads(Path(str(native)+'.build.json').read_text(encoding='utf-8'))
    modules=data['modules'];check('one C/header pair for each source module',len(modules)==len(files) and len(data['sources'])==len(files)+1)
    check('independent startup translation unit',sum(Path(p).name=='_main.c' for p in data['sources'])==1)
    for module in modules:
        header=Path(module['h']).read_text(encoding='utf-8');body=Path(module['c']).read_text(encoding='utf-8')
        check('legal escaped identity: '+module['path'],module['symbol']=='y1_m_'+escape(module['path']))
        check('headers, no C inclusion: '+module['path'],not re.search(r'#\s*include[^\n]*\.c[">]',header+body))
        check('private symbols excluded: '+module['path'],not any(e['name'].startswith('_') for e in module['exports']))
        for export in module['exports']:
            check('public declaration: '+export['symbol'],export['symbol'] in header and re.fullmatch('[A-Za-z][A-Za-z0-9_]*',export['symbol']) is not None)
    util=next(m for m in modules if m['path'].endswith('/math x-测.y1'))
    exports=util['exports'];check('variable and type exports',any(e['name']=='counter' and e['kind']=='variable' for e in exports) and any(e['name']=='Box' and e['kind']=='type' for e in exports))
    typed_symbol=next(e['symbol'] for e in exports if e['name']=='add')+'__typed'
    app=next(m for m in modules if m['path']=='app/app.y1')
    check('typed signature appears in owning module header',f'int32_t {typed_symbol}(Y*y,YLoc loc,int32_t arg0)' in Path(util['h']).read_text(encoding='utf-8'))
    check('typed cross-module call uses exported symbol',f'{typed_symbol}(y,loc,t' in Path(app['c']).read_text(encoding='utf-8'))
    for function in ('fixed_head','view_head'):
        array_symbol=next(e['symbol'] for e in exports if e['name']==function)+'__typed'
        check('typed readonly array parameter: '+function,
              f'int32_t {array_symbol}(Y*y,YLoc loc,YAggregate* arg0)' in Path(util['h']).read_text(encoding='utf-8') and
              f'{array_symbol}(y,loc,a' in Path(app['c']).read_text(encoding='utf-8'))
    picks=[e for e in exports if e['name']=='pick'];check('overload identity',len(picks)==2 and picks[0]['symbol']!=picks[1]['symbol'])
    check('escape-looking names cannot collide',len({e['symbol'] for e in exports if e['name'] in ['a_b','a_5Fb']})==2)
    check('private signatures removed from public overload set',not any(e['name']=='makeHidden' for e in exports) and len([e for e in exports if e['name']=='take'])==1)
    for name,body,error in [('inherited','out(util.length("x"));','unknown exported name'),('reexport','util.localfs.exists("x");','import binding is not exported'),('private-signature','util.makeHidden();','no matching overload')]:
        entry=source/(name+'.y1');entry.write_text('// coding: utf-8\nimport "./math x-测" as util;'+body,encoding='utf-8')
        result=run([compiler,'--emit-c',entry,'-o',work/('bad-'+name)],expected=1)
        check('foreign module visibility: '+name,error in result.stderr);entry.unlink()
    clone=work/'relocated';shutil.copytree(source,clone)
    emitted=work/'emitted'
    run([compiler,'--emit-c',clone/'app.y1','-o',emitted])
    other=json.loads(Path(str(emitted)+'.build.json').read_text(encoding='utf-8'))
    identities=lambda d:{m['path']:(m['symbol'],[(e['name'],e['symbol']) for e in m['exports']]) for m in d['modules']}
    check('module and export identities survive relocation',identities(data)==identities(other))
    # A separate C translation unit calls a public bridge and reads the actual module binding.
    public=next(e['symbol'] for e in exports if e['name']=='counter');twice=next(e['symbol'] for e in exports if e['name']=='twice')
    cfolder=Path(data['c_directory']);probe=cfolder/'probe.c'
    probe.write_text(f'''#include "{Path(util['h']).relative_to(cfolder).as_posix()}"
void test_exports(Y*y){{
    if(!{public}->cell || {public}->cell->scalar!=1)y_fail(y,(YLoc){{0}},"C variable export mismatch");
    YValue value={{0}};value.type={public}->type;value.integer=y_int(7);
    YCell*cell=y_cell(y,value,false);YVec arguments={{0}};
    y_push(y,&arguments,&value);y_push(y,&arguments,cell);
    YValue result={twice}(y,arguments);
    if(result.integer.words[0]!=14 || {public}->cell->scalar!=2)y_fail(y,(YLoc){{0}},"C function export mismatch");
}}
''',encoding='utf-8')
    check('module directories preserved',Path(next(m['c'] for m in modules if m['path']=='app/left/mod.y1')).relative_to(cfolder).as_posix()=='app/left/mod.c')
    startup=cfolder/'_main.c';text=startup.read_text(encoding='utf-8')
    text=text.replace('y_collect(y,true);done:','test_exports(y);y_collect(y,true);done:')
    startup.write_text(text.replace('#include "_program.h"','#include "_program.h"\nvoid test_exports(Y*);'),encoding='utf-8')
    cc=Path((sdk/'compiler.path').read_text(encoding='utf-8').strip());objects=[]
    msvc=os.name=='nt' and cc.name.lower() in ('cl','cl.exe')
    for i,path in enumerate([*map(Path,data['sources']),probe]):
        obj=work/(f'unit-{i}.obj' if msvc else f'unit-{i}.o')
        if msvc:
            run([cc,'/nologo','/std:c11','/utf-8','/MD','/w','/O1','/I'+str(sdk/'include'),'/c',path,'/Fo'+str(obj)])
        else:
            run([cc,'-std=c11','-pedantic-errors','-w','-O1','-I'+str(sdk/'include'),'-c',path,'-o',obj])
        objects.append(obj)
    program=work/('separate.exe' if os.name=='nt' else 'separate')
    if msvc:
        run([cc,'/nologo','/MD',*objects,sdk/'y1_native.lib',sdk/'y1_runtime_static.lib',
             'ws2_32.lib','shell32.lib','/Fe'+str(program),'/link','/STACK:67108864'])
    else:
        run([cc,*objects,sdk/'liby1_native.a',sdk/'liby1_runtime.a',*(['-lws2_32','-lshell32','-Wl,--stack,67108864'] if os.name=='nt' else ['-lm','-ldl','-pthread']),'-o',program])
    result=run([program]);check('independent object compilation, linking and usable public exports',result.stdout=='AULRNZ\n' and not result.stderr)
    # Source modules are not needed by either generated executable.
    for name in files:(source/name).unlink();(clone/name).unlink()
    check('standalone after source deletion',run([native]).stdout=='AULRNZ\n' and run([program]).stdout=='AULRNZ\n')
    args.report.parent.mkdir(parents=True,exist_ok=True)
    args.report.write_text(json.dumps(dict(compiler=str(compiler),passed=len(checks),checks=checks,manifest=data),ensure_ascii=False,indent=2),encoding='utf-8')
    print(f'{len(checks)} compiler module checks passed')


if __name__=='__main__':main()
