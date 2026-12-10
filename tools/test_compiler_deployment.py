"""Check source protection, response files and relocatable native FFI deployment."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import uuid
import tempfile
import struct

ROOT=Path(__file__).resolve().parents[1]


def imports_runtime(binary):
    data=binary.read_bytes();pe=struct.unpack_from('<I',data,0x3c)[0];optional=pe+24
    sections=struct.unpack_from('<H',data,pe+6)[0];size=struct.unpack_from('<H',data,pe+20)[0]
    directory=optional+(112 if struct.unpack_from('<H',data,optional)[0]==0x20b else 96)
    rva=struct.unpack_from('<I',data,directory+8)[0]
    if not rva:return False
    def offset(value):
        for i in range(sections):
            virtual,address,raw,position=struct.unpack_from('<IIII',data,optional+size+i*40+8)
            if address<=value<address+max(virtual,raw):return position+value-address
        return value
    at=offset(rva)
    while any(data[at:at+20]):
        name=struct.unpack_from('<I',data,at+12)[0];start=offset(name)
        if data[start:data.index(b'\0',start)].lower()==b'y1_runtime.dll':return True
        at+=20
    return False


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('compiler',nargs='?',type=Path,default=ROOT/'build/g0'/('y1-g0c.exe' if os.name=='nt' else 'y1-g0c'))
    parser.add_argument('--report',type=Path,default=ROOT/'build/reports/compiler-deployment.json')
    a=parser.parse_args();compiler=a.compiler.resolve(strict=True);sdk=compiler.parent
    work=Path(tempfile.gettempdir())/('yy42-compiler-deployment-'+uuid.uuid4().hex);work.mkdir();checks=[];skipped=[]

    def check(name,ok):
        if not ok:raise AssertionError(name)
        checks.append(name)

    def run(command,status=0,**kw):
        result=subprocess.run(list(map(str,command)),capture_output=True,text=True,encoding='utf-8',timeout=180,**kw)
        expected=status if isinstance(status,tuple) else (status,)
        if result.returncode not in expected:raise AssertionError(dict(command=list(map(str,command)),exit=result.returncode,stdout=result.stdout,stderr=result.stderr))
        return result

    def write(path,text):path.write_text('// coding: utf-8\n'+text,encoding='utf-8')

    source=work/'entry.y1';write(source,'import ./dependency;out("ok\\n");')
    dependency=work/'dependency.y1';write(dependency,'i32 value=1;')
    ordered=work/'ordered';ordered.mkdir()
    write(ordered/'leaf.y1','out("L");')
    write(ordered/'branch.y1','import ./leaf;out("B");')
    write(ordered/'entry.y1','out("E");import ./branch;import ./leaf;out("!");')
    ordered_program=ordered/('ordered.exe' if os.name=='nt' else 'ordered')
    run([compiler,'--keep-c',ordered/'entry.y1','-o',ordered_program])
    ordered_build=json.loads(Path(str(ordered_program)+'.build.json').read_text(encoding='utf-8'))
    expected_sources=['leaf.c','branch.c','entry.c','_main.c']
    check('C11 units emitted in dependency order', [Path(path).name for path in ordered_build['sources']]==expected_sources)
    object_suffix='.obj' if '/std:c11' in ordered_build['command'] else '.o'
    check('final link uses one object per C11 unit',
          [Path(path).name for path in ordered_build['objects']]==[path+object_suffix for path in expected_sources]
          and all(Path(path).is_file() and path in ordered_build['command'] for path in ordered_build['objects'])
          and all(path not in ordered_build['command'] for path in ordered_build['sources']))
    check('dependency build order preserves import execution order',run([ordered_program]).stdout=='ELB!')
    for target in [source,dependency]:
        before=target.read_bytes();result=run([compiler,source,'-o',target],1)
        check('source output protected: '+target.name,'would overwrite a source module' in result.stderr and target.read_bytes()==before)
    alias=work/'alias.y1'
    try:os.link(source,alias)
    except OSError as error:skipped.append('hardlink creation unavailable: '+str(error))
    else:
        before=source.read_bytes();result=run([compiler,source,'-o',alias],1)
        check('hardlink output protected','would overwrite a source module' in result.stderr and source.read_bytes()==before);alias.unlink()
    module_alias=work/'dependency_alias.y1'
    try:os.link(dependency,module_alias)
    except OSError as error:skipped.append('module hardlink creation unavailable: '+str(error))
    else:
        write(source,'import ./dependency;import ./dependency_alias as alias;dependency.value=7;assert(alias.value==7);out("ok\\n");')
        linked=work/('linked.exe' if os.name=='nt' else 'linked');run([compiler,source,'-o',linked])
        linked_data=json.loads(Path(str(linked)+'.build.json').read_text(encoding='utf-8'))
        check('hardlink modules share initialization and storage',len(linked_data['modules'])==2 and run([linked]).stdout=='ok\n');module_alias.unlink()
    # Clone the SDK so the original build remains available throughout this check.
    detached=work/'sdk-\u6d4b';detached.mkdir()
    for name in [compiler.name,'compiler.path']:
        shutil.copy2(sdk/name,detached/name)
    for pattern in ['*.a','*.lib','*.dll','*.so']:
        for path in sdk.glob(pattern):shutil.copy2(path,detached/path.name)
    shutil.copytree(sdk/'include',detached/'include');shutil.copytree(sdk/'builtins',detached/'builtins')
    library=detached/'lib';(library/'deps').mkdir(parents=True)
    fixture=sdk/('y1_native_fixture.dll' if os.name=='nt' else 'liby1_native_fixture.so')
    copied=library/'deps'/fixture.name;shutil.copy2(fixture,copied)
    (library/'libraries.conf').write_text('fixture=./deps/'+fixture.name+'\n',encoding='utf-8')
    standalone=work/'run-\u6d4b';standalone.mkdir();program=standalone/('app.exe' if os.name=='nt' else 'app')
    ffi_source=work/'ffi.y0.name.y1'
    write(ffi_source,'''extern("fixture"){fn add(i32 a,i32 b)i32 as "add_i32";}
assert(add(19,23)==42);
assert(sizeof(i32)==4);
fn named(i32 x)i32{assert($0=="named" && $#==1);return $1;}
assert(named(7)==7);
f32 x=0x1.000002p0f32;f32 z=0x1.fffffcp-1f32;
assert(x*z-1.0f32==0.0f32);
out($0);out("\\n");
''')
    cc=detached/compiler.name
    run([cc,'-O2','--keep-c',ffi_source,'-o',program])
    data=json.loads(Path(str(program)+'.build.json').read_text(encoding='utf-8'))
    check('C compiler uses a response file',len(data['invocation'])==2 and data['invocation'][1].startswith('@') and Path(data['invocation'][1][1:]).is_file())
    msvc='/std:c11' in data['command']
    check('strict floating point disables contraction',('/fp:strict' if msvc else '-ffp-contract=off') in data['command'])
    check('relative FFI resource deployed',len(data['runtime_resources'])==1 and (Path(str(program)+'.lib')/data['runtime_resources'][0]['name']).is_file())
    header=detached/'include/y1_aot.h';original_header=header.read_text(encoding='utf-8')
    header.write_text(original_header.replace('#define Y1_AOT_ABI '+str(data['aot_abi']),'#define Y1_AOT_ABI '+str(data['aot_abi']+1)),encoding='utf-8')
    try:
        if msvc:
            # cl reads path arguments in the active code page, so reuse the driver's ASCII staging area.
            staging=Path(data['working_directory'])
            shutil.copy2(header, staging/'_sdk/include/y1_aot.h')
            mismatch=run([data['command'][0],'/nologo','/std:c11','/Zs','/I_sdk/include','_main.c'],(1,2),cwd=staging)
        else:
            mismatch=run([data['command'][0],'-std=c11','-pedantic-errors','-w','-fsyntax-only','-I'+str(detached/'include'),*data['sources']],1)
        check('mismatched SDK ABI rejected','generated program requires a matching Y1 SDK' in mismatch.stdout+mismatch.stderr)
    finally:header.write_text(original_header,encoding='utf-8')
    if os.name=='nt':
        runtime=detached/'y1_runtime.dll';original=hashlib.sha256(runtime.read_bytes()).hexdigest()
        shared=detached/'shared.exe';run([cc,'--runtime-linkage=shared',ffi_source,'-o',shared]);run([shared])
        check('runtime copy cannot truncate its own SDK',hashlib.sha256(runtime.read_bytes()).hexdigest()==original)
        if imports_runtime(cc):skipped.append('compiler itself uses the shared runtime; cannot hide its required DLL')
        else:
            hidden=runtime.with_suffix('.unavailable');runtime.rename(hidden)
            try:
                failed=run([cc,'--runtime-linkage=shared',ffi_source,'-o',work/'missing-runtime.exe'],1)
                check('missing required runtime is reported','required native support file unavailable' in failed.stderr)
            finally:hidden.rename(runtime)
    # Move only the executable and its deployed libraries to a different directory.
    relocated=work/'relocated';relocated.mkdir();moved=relocated/program.name;shutil.copy2(program,moved)
    shutil.copytree(Path(str(program)+'.lib'),Path(str(moved)+'.lib'))
    for path in standalone.glob('*.dll'):shutil.copy2(path,relocated/path.name)
    unavailable=work/'sdk-unavailable'
    check('SDK move remains within test workspace',detached.resolve().is_relative_to(work.resolve()) and unavailable.resolve().is_relative_to(work.resolve()))
    detached.rename(unavailable);ffi_source.unlink();source.unlink();dependency.unlink()
    environment=dict(os.environ);environment.pop('YY42_LIBFFI',None)
    result=run([moved],env=environment,cwd=relocated)
    check('native FFI runs without original SDK or source',result.stdout==data['entry']+'\n' and not result.stderr)
    a.report.parent.mkdir(parents=True,exist_ok=True)
    a.report.write_text(json.dumps(dict(compiler=str(compiler),passed=len(checks),checks=checks,skipped=skipped,manifest=data),ensure_ascii=False,indent=2),encoding='utf-8')
    print(f'{len(checks)} compiler deployment checks passed ({len(skipped)} skipped)')


if __name__=='__main__':main()
