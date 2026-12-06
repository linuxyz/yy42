"""Run the Y1-written QBE driver all the way through native execution."""
from pathlib import Path
import argparse
import json
import os
import subprocess
import sys
import tempfile
import uuid
from build_g1 import stage

ROOT = Path(__file__).resolve().parents[1]


def main():
    sys.stdout.reconfigure(encoding="utf-8")
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--binary', type=Path, default=ROOT/'build/g0'/('y1-g0.exe' if os.name=='nt' else 'y1-g0'))
    parser.add_argument('--qbe', type=Path, default=ROOT/'build/tools/qbe-1.3'/('qbe.exe' if os.name=='nt' else 'qbe'))
    parser.add_argument('--cc', type=Path, default=Path(r'C:\DevHome\.tools\llvm-mingw\bin\clang.exe'))
    parser.add_argument('--g1', action='store_true', help='Use the Y1-written g1 interpreter')
    args = parser.parse_args()
    work = Path(tempfile.gettempdir())/('yy42-native-'+uuid.uuid4().hex)
    work.mkdir()
    output = work/'answer 中 program.exe'
    prefix = [str(args.binary.resolve())]
    if args.g1:
        binary, entry = stage()
        prefix = [str(binary), str(entry)]
    result = subprocess.run([*prefix, str(ROOT/'examples/compiler/qbe_native.y1'),
                             str(args.qbe.resolve()), str(args.cc.resolve()), str(output),
                             'amd64_win' if os.name=='nt' else 'amd64_sysv'],
                            capture_output=True, encoding='utf-8', timeout=180)
    if result.returncode or result.stdout!='ok\n':
        raise SystemExit(f'Y1 native pipeline failed: {result.returncode}\n{result.stdout}\n{result.stderr}')
    assert output.is_file() and output.with_name(output.name+'.s').is_file()
    report = ROOT/'build/reports'/('g1-native-pipeline.json' if args.g1 else 'native-pipeline.json')
    report.parent.mkdir(parents=True, exist_ok=True)
    report.write_text(json.dumps({'passed':True,'output':str(output),'qbe':str(args.qbe.resolve()),
                                  'generated_by':'examples/compiler/qbe_native.y1','native_exit':42,
                                  'interpreter':'g1' if args.g1 else 'g0'},indent=2),encoding='utf-8')
    print('Y1 -> QBE IL -> assembly -> native executable -> exit 42: passed')
    print(output)


if __name__ == '__main__':
    main()
