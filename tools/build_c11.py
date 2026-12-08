"""Build C11 g0 with LLVM-MinGW, w64devkit GCC, or a system C compiler."""
from pathlib import Path
import argparse
import concurrent.futures
import ctypes
import json
import os
import shutil
import subprocess
import sys
import time
from generations import write_metadata

ROOT = Path(__file__).resolve().parents[1]


def install_executable(candidate, destination):
    for attempt in range(30):
        try:
            os.replace(candidate, destination)
            return
        except PermissionError as error:
            if os.name != 'nt' or getattr(error, 'winerror', None) not in (5, 32, 33):
                raise
            if attempt == 29:
                raise SystemExit(
                    f'Cannot replace {destination}. If it is running, close it or use '
                    f'--build-dir. Linked candidate: {candidate}'
                ) from error
            time.sleep(0.1)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--debug', action='store_true')
    parser.add_argument('--runtime-linkage', choices=('static','shared'), default='static')
    parser.add_argument('--toolchain', choices=('auto', 'llvm-mingw', 'w64devkit', 'system'), default='auto')
    parser.add_argument('--cc', help='C compiler executable; overrides CC and toolchain selection')
    parser.add_argument('--build-dir', type=Path)
    parser.add_argument('--ffi-headers', choices=('auto', 'system', 'bundled'), default='auto')
    parser.add_argument('--jobs', type=int, default=2)
    args = parser.parse_args()
    if args.jobs < 1:
        parser.error('--jobs must be positive')
    subprocess.run([sys.executable,str(ROOT/'tools/generate_runtime_api.py')],check=True)
    subprocess.run([sys.executable,str(ROOT/'tools/generate_c_templates.py')],check=True)
    windows = os.name == 'nt'
    llvm = Path('C:/DevHome/.tools/llvm-mingw/bin/clang.exe')
    w64 = Path('C:/Apps/w64devkit/bin/gcc.exe')
    compiler = args.cc or os.environ.get('CC')
    if not compiler:
        if args.toolchain == 'w64devkit':
            compiler = str(w64)
        elif args.toolchain == 'llvm-mingw':
            compiler = str(llvm)
        elif args.toolchain == 'auto' and windows and llvm.exists():
            compiler = str(llvm)
        else:
            compiler = shutil.which('cc') or shutil.which('gcc') or shutil.which('clang')
    if not compiler:
        parser.error('A C11 compiler is required; specify --cc or CC')
    compiler = shutil.which(compiler) or compiler
    build = args.build_dir or ROOT/'build'/('g0-w64devkit' if args.toolchain == 'w64devkit' else 'g0')
    build = build.resolve()
    build.mkdir(parents=True, exist_ok=True)
    system_ffi = False
    if args.ffi_headers != 'bundled':
        probe = subprocess.run([compiler, '-std=c11', '-E', '-x', 'c', '-'],
                               input='#include <ffi.h>\n', capture_output=True, encoding='utf-8')
        system_ffi = probe.returncode == 0
        if args.ffi_headers == 'system' and not system_ffi:
            parser.error('System libffi headers are unavailable; install libffi-devel/libffi-dev or use bundled headers')
    flags = ['-std=c11', '-pedantic-errors', '-Wall', '-Wextra', '-Wno-parentheses',
             '-Wno-misleading-indentation', '-I'+str(ROOT/'g0/include'),
             '-O0' if args.debug else '-O2']
    if not system_ffi:
        target = subprocess.check_output([compiler, '-dumpmachine'], encoding='utf-8').strip()
        if 'x86_64' not in target:
            parser.error('Bundled libffi headers support x86-64; use system headers for another target')
        flags += ['-I'+str(ROOT/'third_party/libffi')]
    if not windows:
        flags += ['-D_GNU_SOURCE', '-D_FILE_OFFSET_BITS=64', '-fPIC', '-pthread']
    if args.debug:
        flags += ['-g']
    libraries = ['-lws2_32', '-lshell32'] if windows else ['-lm', '-ldl', '-pthread']
    link_flags = ['-Wl,--stack,67108864'] if windows else []
    if not args.debug:
        link_flags += ['-Wl,-s']
    config = json.dumps({'compiler': compiler, 'flags': flags, 'platform': sys.platform,
                         'ffi_headers': 'system' if system_ffi else 'bundled',
                         'runtime_linkage': args.runtime_linkage}, sort_keys=True)
    settings = build/'compile-settings.json'
    rebuild = not settings.exists() or settings.read_text() != config
    headers = [p for p in (ROOT/'g0').rglob('*') if p.suffix in ('.h', '.inc', '.def') and 'compiler' not in p.relative_to(ROOT/'g0').parts and p.name!='compiler.h']
    if not system_ffi:
        headers += list((ROOT/'third_party/libffi').glob('*.h'))
    newest_header = max(p.stat().st_mtime for p in headers)
    print('Compiler:', compiler, flush=True)
    print('libffi headers:', 'system' if system_ffi else 'bundled', flush=True)

    def compile_one(source):
        obj = build/source.relative_to(ROOT/'g0').with_suffix('.o').as_posix().replace('/', '_')
        dependency=max(source.stat().st_mtime,newest_header)
        if 'compiler' in source.relative_to(ROOT/'g0').parts:dependency=max(dependency,(ROOT/'g0/include/compiler.h').stat().st_mtime)
        if source==ROOT/'g0/compiler/emit_c.c':dependency=max(dependency,*(p.stat().st_mtime for p in (ROOT/'g0/compiler').glob('*.inc')))
        if rebuild or not obj.exists() or obj.stat().st_mtime < dependency:
            print('CC', source.relative_to(ROOT), flush=True)
            subprocess.run([compiler, *flags, '-c', str(source), '-o', str(obj)], check=True)
        return obj

    with concurrent.futures.ThreadPoolExecutor(max_workers=args.jobs) as pool:
        objects = list(pool.map(compile_one, sorted((ROOT/'g0').rglob('*.c'))))
    sources = sorted((ROOT/'g0').rglob('*.c'))
    runtime_objects = [obj for src,obj in zip(sources,objects) if 'shared' in src.parts]
    core_objects = [obj for src,obj in zip(sources,objects) if 'shared' not in src.parts and src.name != 'main.c']
    main_object = next(obj for src,obj in zip(sources,objects) if src.name == 'main.c')
    ar = subprocess.check_output([compiler, '-print-prog-name=ar'], encoding='utf-8').strip()
    def archive(name, members):
        result = build/('lib'+name+'.a')
        temporary = result.with_suffix('.new.a')
        if temporary.exists(): temporary.unlink()
        subprocess.run([ar, 'rcs', str(temporary), *map(str,members)], check=True)
        os.replace(temporary,result)
        return result
    runtime_archive = archive('y1_runtime',runtime_objects)
    core_archive = archive('y1_core',core_objects)
    native_vm=build/'native_vm.o'
    subprocess.run([compiler,*flags,'-DY1_AOT_ONLY','-c',str(ROOT/'g0/runtime/vm.c'),'-o',str(native_vm)],check=True)
    native_objects=[obj for src,obj in zip(sources,objects) if 'shared' not in src.parts and
                    src.name!='main.c' and src!=ROOT/'g0/runtime/vm.c' and 'compiler' not in src.parts and 'frontend' not in src.parts]
    archive('y1_native',[*native_objects,native_vm])
    shared_objects = []
    for source in sorted((ROOT/'g0/runtime/shared').glob('*.c')):
        obj = build/('shared_'+source.stem+'.o')
        if rebuild or not obj.exists() or obj.stat().st_mtime < max(source.stat().st_mtime,newest_header):
            subprocess.run([compiler,*flags,'-DY1_RUNTIME_SHARED','-DY1_RUNTIME_BUILD','-c',str(source),'-o',str(obj)],check=True)
        shared_objects.append(obj)
    shared_library = build/('y1_runtime.dll' if windows else 'liby1_runtime.so')
    shared_link = ['-Wl,--out-implib,'+str(build/'liby1_runtime.dll.a')] if windows else ['-Wl,-soname,liby1_runtime.so']
    subprocess.run([compiler,'-shared',*map(str,shared_objects),*([str(ROOT/'g0/runtime/shared/runtime_exports.def')] if windows else []),*shared_link,*link_flags,
                    *(['-lws2_32'] if windows else ['-lm','-pthread']),'-o',str(shared_library)],check=True)
    runtime_link = [str(runtime_archive)]
    if args.runtime_linkage == 'shared':
        runtime_link = [str(build/'liby1_runtime.dll.a')] if windows else ['-L'+str(build),'-ly1_runtime','-Wl,-rpath,$ORIGIN']
    link_inputs = [str(core_archive),*runtime_link]
    suffix = '.exe' if windows else ''
    binary = build/('y1-g0'+suffix)
    linked = build/('y1-g0-link'+suffix)
    compiler_binary = build/('y1-g0c'+suffix)
    compiler_linked = build/('y1-g0c-link'+suffix)
    lsp_binary = build/('y1-lsp'+suffix)
    lsp_linked = build/('y1-lsp-link'+suffix)
    compiler_main=build/'compiler_main.o'
    subprocess.run([compiler,*flags,'-DY1_COMPILER_ENTRY','-c',str(ROOT/'g0/main.c'),'-o',str(compiler_main)],check=True)
    for obj, candidate in ((main_object, linked), (compiler_main, compiler_linked)):
        subprocess.run([compiler, str(obj), *link_inputs, *link_flags, *libraries, '-o', str(candidate)], check=True)
    subprocess.run([compiler, *flags, str(ROOT/'lsp/main.c'), str(ROOT/'lsp/json.c'),
                    *link_inputs, *link_flags, *libraries, '-o', str(lsp_linked)], check=True)
    install_executable(compiler_linked, compiler_binary)
    install_executable(linked, binary)
    (build/'compiler.path').write_text(str(compiler)+'\n',encoding='utf-8')
    settings.write_text(config)
    (build/'include').mkdir(exist_ok=True)
    for header in ['y1_runtime.h','y1_std.h','y1_math.def','y1_std_api.inc','y1_core_api.inc','yy42.h','builtins.h','platform.h','y1_aot.h','scalar_plan.h','analysis.h']:
        shutil.copy2(ROOT/'g0/include'/header,build/'include'/header)
    (build/'builtins').mkdir(exist_ok=True)
    shutil.copy2(ROOT/'g0/builtins/table.def',build/'builtins/table.def')
    shutil.copytree(ROOT/'lib', build/'lib', dirs_exist_ok=True)
    (build/'lib/sys/abi.y1').write_text('// coding: utf-8\nusing Size = u%d;\nusing Int = i%d;\nusing Long = i%d;\n' %
        (ctypes.sizeof(ctypes.c_size_t)*8, ctypes.sizeof(ctypes.c_int)*8, ctypes.sizeof(ctypes.c_long)*8), encoding='utf-8')
    (build/'lib/libraries.conf').write_text('c='+('ucrtbase.dll' if windows else 'libc.so.6')+'\n', encoding='utf-8')
    fixture = build/('y1_native_fixture.dll' if windows else 'liby1_native_fixture.so')
    fixture_source = ROOT/'tests/native/fixture.c'
    if rebuild or not fixture.exists() or fixture.stat().st_mtime < fixture_source.stat().st_mtime:
        subprocess.run([compiler, '-std=c11', '-shared', *([] if windows else ['-fPIC', '-pthread']), str(fixture_source), '-o', str(fixture)], check=True)
    if windows:
        ffi_candidates = [Path(compiler).parent/'libffi-8.dll', llvm.parent/'libffi-8.dll']
        ffi = next((p for p in ffi_candidates if p.exists()), None)
        if ffi and (not (build/ffi.name).exists() or (build/ffi.name).read_bytes() != ffi.read_bytes()):
            shutil.copy2(ffi, build/ffi.name)
    for source, name in [('integer_driver.c', 'integer_driver'), ('builtin_registry.c', 'builtin_registry_test'), ('scalar_vm.c', 'scalar_vm_test')]:
        subprocess.run([compiler, *flags, str(ROOT/'tests/native'/source), *link_inputs, *libraries,
                        '-o', str(build/(name+suffix))], check=True)
    subprocess.run([str(build/('builtin_registry_test'+suffix))], check=True)
    subprocess.run([str(build/('scalar_vm_test'+suffix))], check=True)
    subprocess.run([str(binary), '--emit-builtin-modules', str(build/'lib')], check=True)
    subprocess.run([sys.executable, str(ROOT/'tools/sync_builtins.py'), str(binary)], check=True)
    shutil.copy2(ROOT/'lib/builtins.json',build/'lib/builtins.json')
    subprocess.run([sys.executable, str(ROOT/'tools/test_runtime.py'), str(build)], check=True)
    write_metadata(binary)
    install_executable(lsp_linked, lsp_binary)
    print(binary, flush=True)


if __name__ == '__main__':
    main()
