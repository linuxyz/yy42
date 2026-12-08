"""Compare two matched C11 SDKs using identical generated C for each Y1 optimization mode."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import statistics
import subprocess
import time
from bench_fannkuch import EXPECTED

ROOT=Path(__file__).resolve().parents[1]


def digest(path):return hashlib.sha256(path.read_bytes()).hexdigest()


def timed_run(command,timeout=180):
    start=time.perf_counter()
    process=subprocess.Popen(command,stdout=subprocess.PIPE,stderr=subprocess.PIPE,text=True,encoding='utf-8')
    try:stdout,stderr=process.communicate(timeout=timeout)
    except subprocess.TimeoutExpired:
        process.kill();process.communicate();raise
    wall=time.perf_counter()-start
    # The process handle remains valid after communicate, including on Windows.
    import ctypes
    from ctypes import wintypes
    times=[wintypes.FILETIME() for _ in range(4)]
    get_times=ctypes.WinDLL('kernel32',use_last_error=True).GetProcessTimes
    get_times.argtypes=[wintypes.HANDLE,*([ctypes.POINTER(wintypes.FILETIME)]*4)]
    if not get_times(wintypes.HANDLE(int(process._handle)),*(ctypes.byref(t) for t in times)):
        raise ctypes.WinError(ctypes.get_last_error())
    cpu=sum((t.dwHighDateTime<<32)|t.dwLowDateTime for t in times[2:])/10_000_000
    return dict(seconds=wall,cpu_seconds=cpu,exit=process.returncode,stdout=stdout,stderr=stderr)


def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--llvm',type=Path,default=ROOT/'build/g0')
    p.add_argument('--gcc',type=Path,default=ROOT/'build/g0c-w64devkit')
    p.add_argument('--modes',nargs='+',choices=['0','1','2','x'],default=['0','1','2','x'])
    p.add_argument('--n',type=int,default=9)
    p.add_argument('--repeats',type=int,default=5)
    p.add_argument('--run-only',action='store_true',help='Reuse existing binaries; do not rebuild')
    p.add_argument('--include-interpreters',action='store_true')
    p.add_argument('--report',type=Path,default=ROOT/'build/reports/c-toolchains.json')
    a=p.parse_args()
    if os.name!='nt':p.error('This comparison uses the Windows LLVM-MinGW and w64devkit SDKs')
    if a.n not in EXPECTED or a.repeats<1:p.error('invalid benchmark size or repeat count')
    sdks={'llvm':a.llvm.resolve(),'gcc':a.gcc.resolve()};work=ROOT/'build/c-toolchains';work.mkdir(exist_ok=True)
    source=ROOT/'examples/benchmarks/fannkuch-redux-optimized.y1'
    toolchains={}
    for name,sdk in sdks.items():
        config=json.loads((sdk/'compile-settings.json').read_text(encoding='utf-8'));cc=config['compiler']
        toolchains[name]=dict(sdk=str(sdk),cc=cc,version=subprocess.check_output([cc,'--version'],text=True).splitlines()[0],
                              g0_bytes=(sdk/'y1-g0.exe').stat().st_size,g0c_bytes=(sdk/'y1-g0c.exe').stat().st_size,
                              g0_sha256=digest(sdk/'y1-g0.exe'),g0c_sha256=digest(sdk/'y1-g0c.exe'),build=config)
    report=dict(n=a.n,repeats=a.repeats,source=str(source),source_sha256=digest(source),toolchains=toolchains,
                methodology='Identical generated C per mode, matched SDK and compiler; one warmup, alternating fresh processes, startup included; median wall and process CPU time.',builds=[],measurements=[],summary=[])
    expected=f'{EXPECTED[a.n][0]}\nPfannkuchen({a.n}) = {EXPECTED[a.n][1]}\n'
    binaries={}
    for mode_index,mode in enumerate(a.modes):
        cfile=work/('fannkuch-O'+mode+'.c11')
        if not a.run_only:
            if mode == 'x':
                # Ox has its own native check policy. Retain that build's C.
                seed = work/'fannkuch-Ox.exe'
                subprocess.run([str(sdks['llvm']/'y1-g0c.exe'),'-Ox','--keep-c',str(source),'-o',str(seed)],check=True)
            else:
                subprocess.run([str(sdks['llvm']/'y1-g0c.exe'),'--emit-c',str(source),'-o',str(cfile)],check=True)
        manifest = work/'fannkuch-Ox.exe.build.json' if mode == 'x' else Path(str(cfile)+'.build.json')
        if a.run_only and not manifest.exists():
            manifest = Path(str(cfile)+'.build.json')
        emitted=json.loads(manifest.read_text(encoding='utf-8'))
        c_sources=[Path(x) for x in emitted['sources']]
        c_digest=hashlib.sha256(''.join(digest(p) for p in c_sources).encode('ascii')).hexdigest()
        for name in (list(sdks) if mode_index%2==0 else list(reversed(sdks))):
            sdk=sdks[name];binary=work/(name+'-O'+mode+'.exe');binaries[(mode,name)]=binary
            command=[toolchains[name]['cc'],'-std=c11','-pedantic-errors','-w','-O'+('3' if mode=='x' else mode),
                     *(['-ffast-math'] if mode=='x' else ['-ffp-contract=off']),'-I'+str(sdk/'include'),*map(str,c_sources),str(sdk/'liby1_native.a'),
                     str(sdk/'liby1_runtime.a'),'-lws2_32','-lshell32','-Wl,--stack,67108864','-o',str(binary)]
            start=time.perf_counter();built=(subprocess.CompletedProcess(command,0,'','') if a.run_only else subprocess.run(command,capture_output=True,text=True,encoding='utf-8',timeout=240))
            observation=dict(toolchain=name,mode=mode,command=command,seconds=None if a.run_only else time.perf_counter()-start,exit=built.returncode,reused=a.run_only,
                             stdout=built.stdout,stderr=built.stderr,c_sha256=c_digest,c_sources=list(map(str,c_sources)))
            report['builds'].append(observation)
            if built.returncode:raise RuntimeError(observation)
            observation.update(bytes=binary.stat().st_size,sha256=digest(binary))
            readobj=Path('C:/DevHome/.tools/llvm-mingw/bin/llvm-readobj.exe')
            if readobj.exists():
                imports=subprocess.check_output([str(readobj),'--coff-imports',str(binary)],text=True)
                observation['dlls']=[line.strip()[6:] for line in imports.splitlines() if line.strip().startswith('Name: ')]
            elapsed='reused' if a.run_only else f'{observation["seconds"]:.3f}s'
            print(f'build {name} O{mode}: {elapsed} {observation["bytes"]} bytes',flush=True)
    # Keep timed runs separate from the compilation phase.
    run_modes=list(a.modes)+(['interpreter'] if a.include_interpreters else [])
    for mode in run_modes:
        for iteration in range(-1,a.repeats):
            for name in (list(sdks) if iteration%2==0 else list(reversed(sdks))):
                binary=sdks[name]/'y1-g0.exe' if mode=='interpreter' else binaries[(mode,name)]
                command=[str(binary),*([str(source)] if mode=='interpreter' else []),str(a.n)]
                result=dict(mode=mode,toolchain=name,iteration=iteration,warmup=iteration<0,**timed_run(command))
                report['measurements'].append(result)
                if result['exit'] or result['stdout']!=expected or result['stderr']:raise RuntimeError(result)
                print(f'run {name} O{mode} iteration={iteration}: wall={result["seconds"]:.4f}s cpu={result["cpu_seconds"]:.4f}s',flush=True)
                a.report.parent.mkdir(parents=True,exist_ok=True)
                a.report.write_text(json.dumps(report,indent=2),encoding='utf-8')
        medians={name:statistics.median(x['seconds'] for x in report['measurements'] if x['toolchain']==name and x['mode']==mode and not x['warmup']) for name in sdks}
        cpu={name:statistics.median(x['cpu_seconds'] for x in report['measurements'] if x['toolchain']==name and x['mode']==mode and not x['warmup']) for name in sdks}
        sizes={name:toolchains[name]['g0_bytes'] for name in sdks} if mode=='interpreter' else {x['toolchain']:x['bytes'] for x in report['builds'] if x['mode']==mode}
        report['summary'].append(dict(mode=mode,wall_seconds=medians,cpu_seconds=cpu,bytes=sizes,gcc_over_llvm=medians['gcc']/medians['llvm']))
    a.report.parent.mkdir(parents=True,exist_ok=True);a.report.write_text(json.dumps(report,indent=2),encoding='utf-8')
    print(json.dumps(report['summary'],indent=2))


if __name__=='__main__':main()
