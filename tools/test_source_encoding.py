"""Check file decoding through the C11 g0 command line."""
from pathlib import Path
import argparse
import concurrent.futures
import json
import subprocess
import tempfile
import uuid
import os

ROOT = Path(__file__).resolve().parents[1]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('binary', nargs='?', type=Path, default=ROOT/'build/g0'/('y1-g0.exe' if os.name=='nt' else 'y1-g0'))
    args = parser.parse_args()
    binary = args.binary.resolve(strict=True)
    body = 'str text="é";assert(ord(text)==u32(233));out("ok\\n");\n'
    cases = [
        ('utf8.y1', ('// coding: utf-8\n'+body).encode(), True),
        ('utf8_bom.y1', b'\xef\xbb\xbf'+body.encode(), True),
        ('utf16_le.y1', b'\xff\xfe'+body.encode('utf-16le'), True),
        ('utf16_be.y1', b'\xfe\xff'+body.encode('utf-16be'), True),
        ('latin1.y1', ('// coding: latin-1\n'+body).encode('latin1'), True),
        ('cp1252.y1', ('# coding=cp1252\n'+body).encode('cp1252'), True),
        ('second_line.y1', ('// source file\n// coding: latin-1\n'+body).encode('latin1'), True),
        ('shebang.y1', ('#!/usr/bin/env y1-g0\n// coding: utf-8\n'+body).encode(), True),
        ('unknown.y1', b'// coding: does-not-exist\nout("bad");', False),
        ('bom_conflict.y1', b'\xef\xbb\xbf// coding: cp1252\nout("bad");', False),
        ('invalid_utf8.y1', b'// coding: utf-8\nstr text="\xff";', False),
        ('utf8.y0', body.encode(), True),
        ('latin1.y0', ('// coding: latin-1\n'+body).encode('latin1'), False),
        ('utf16.y0', b'\xff\xfe'+body.encode('utf-16le'), False),
    ]
    work = Path(tempfile.gettempdir())/('yy42-source-'+uuid.uuid4().hex)
    work.mkdir()

    def run(case):
        name, data, success = case
        path = work/name
        path.write_bytes(data)
        checked = subprocess.run([str(binary), '--check', str(path)], capture_output=True, timeout=20)
        ran = subprocess.run([str(binary), str(path)], capture_output=True, timeout=20)
        passed = ((checked.returncode == ran.returncode == 0 and ran.stdout == b'ok\n') if success
                  else (checked.returncode == ran.returncode == 1 and not ran.stdout
                        and b': error:' in checked.stderr))
        return {'case': name, 'passed': passed, 'check_exit': checked.returncode,
                'exit': ran.returncode, 'stdout': ran.stdout.decode('utf-8', errors='replace'),
                'stderr': ran.stderr.decode('utf-8', errors='replace')}

    with concurrent.futures.ThreadPoolExecutor(max_workers=3) as pool:
        results = list(pool.map(run, cases))
    failures = [item for item in results if not item['passed']]
    report = ROOT/'build/reports/source-encoding.json'
    report.parent.mkdir(parents=True, exist_ok=True)
    report.write_text(json.dumps({'total': len(results), 'passed': len(results)-len(failures),
                                 'observations': results}, ensure_ascii=False, indent=2), encoding='utf-8')
    for item in failures:
        print(item)
    print(f'{len(results)-len(failures)}/{len(results)} source encoding tests passed')
    raise SystemExit(bool(failures))


if __name__ == '__main__':
    main()
