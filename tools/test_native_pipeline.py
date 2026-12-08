"""Run the Y1-written QBE driver all the way through native execution."""
from pathlib import Path
import argparse
import json
import os
import shutil
import subprocess
import sys
import tempfile
import uuid
from build_g1 import DEFAULT_BUILD_DIR, DEFAULT_HOST, stage

ROOT = Path(__file__).resolve().parents[1]


def main():
    sys.stdout.reconfigure(encoding="utf-8")
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--binary', type=Path, default=DEFAULT_HOST, help='g0 executable or the g1 bootstrap host')
    parser.add_argument('--qbe', help='QBE executable path or name on PATH')
    parser.add_argument('--cc', help='C compiler executable or name on PATH')
    parser.add_argument('--g1', action='store_true', help='Use the Y1-written g1 interpreter')
    parser.add_argument('--build-dir', type=Path, default=DEFAULT_BUILD_DIR, help='g1 staging directory')
    args = parser.parse_args()
    binary = args.binary.resolve()
    if not binary.is_file():
        parser.error(f'g0 executable not found: {binary}')
    bundled_qbe = ROOT/'build/tools/qbe-1.3'/('qbe.exe' if os.name=='nt' else 'qbe')
    qbe_command = args.qbe or (str(bundled_qbe) if bundled_qbe.is_file() else shutil.which('qbe'))
    qbe = Path(shutil.which(qbe_command) or qbe_command).resolve() if qbe_command else bundled_qbe
    if not qbe.is_file():
        parser.error(f'QBE executable not found: {qbe}; build it with tools/build_qbe.py or pass --qbe')
    compiler_path = binary.parent / 'compiler.path'
    cc = args.cc or os.environ.get('CC')
    if not cc and compiler_path.is_file():
        cc = compiler_path.read_text(encoding='utf-8').strip()
    if not cc:
        cc = shutil.which('cc') or shutil.which('gcc') or shutil.which('clang')
    resolved_cc = (shutil.which(cc) or str(Path(cc).resolve())) if cc else ''
    if not resolved_cc or not Path(resolved_cc).is_file():
        parser.error(f'C compiler not found: {cc or "no compiler on PATH"}; specify --cc or CC')

    work = Path(tempfile.gettempdir())/('yy42-native-'+uuid.uuid4().hex)
    work.mkdir()
    output = work/('answer 中 program.exe' if os.name == 'nt' else 'answer 中 program')
    prefix = [str(binary)]
    if args.g1:
        binary, entry = stage(binary, args.build_dir)
        prefix = [str(binary), str(entry)]
    target = 'amd64_win' if os.name == 'nt' else 'amd64_sysv'
    result = subprocess.run([*prefix, str(ROOT/'examples/compiler/qbe_native.y1'),
                             str(qbe), resolved_cc, str(output), target],
                            capture_output=True, encoding='utf-8', timeout=180)
    if result.returncode or result.stdout!='ok\n':
        raise SystemExit(f'Y1 native pipeline failed: {result.returncode}\n{result.stdout}\n{result.stderr}')
    assert output.is_file() and output.with_name(output.name+'.s').is_file()
    report = ROOT/'build/reports'/('g1-native-pipeline.json' if args.g1 else 'native-pipeline.json')
    report.parent.mkdir(parents=True, exist_ok=True)
    report.write_text(json.dumps({'passed':True,'output':str(output),'qbe':str(qbe),
                                  'host':str(binary),'cc':resolved_cc,'target':target,
                                  'generated_by':'examples/compiler/qbe_native.y1','native_exit':42,
                                  'interpreter':'g1' if args.g1 else 'g0'},indent=2),encoding='utf-8')
    print('Y1 -> QBE IL -> assembly -> native executable -> exit 42: passed')
    print(output)


if __name__ == '__main__':
    main()
