"""Check the bootstrap g1 REPL using its staged, pinned host."""
from pathlib import Path
import json
import os
import subprocess

ROOT = Path(__file__).resolve().parents[1]


def main():
    directory = ROOT / 'build/g1'
    generation = json.loads((directory/'generation.json').read_text(encoding='utf-8'))
    binary = directory/generation['host']
    cases = [
        ('persistent', 'i32 x = 2;\nx += 3;\nx\n:quit\n', '5\n', 0),
        ('multiline_function', 'fn twice(i32 n) i32 {\nreturn n * 2;\n}\ntwice(21)\n', '42\n', 0),
        ('reset', 'i32 x = 1;\n:reset\ni32 x = 7;\nx\n', '7\n', 0),
        ('cancel', 'fn abandoned() {\n:cancel\n2 + 3\n', '5\n', 0),
        ('literal_delimiters', 'str s = ")";\ns\n', ')\n', 0),
        ('array', 'i32[*] a = [1, 2];\na.append(3);\na\n', '[1, 2, 3]\n', 0),
        ('short_circuit', 'i32[*] a=[1];\nfalse && a[9] == 1\n', 'false\n', 0),
        ('typed_literal', 'u32 mask = 0xFFFF_FFFFu32;\nmask\n', '4294967295\n', 0),
        ('raw_literal', 'str text = R"tag(hello\\n)tag";\ntext\n', 'hello\\n\n', 0),
        ('multiline_raw', 'str text = R"tag(first\nsecond)tag";\ntext\n', 'first\nsecond\n', 0),
        ('hex_float', '0x1.8p+1\n', '3\n', 0),
        ('position_result', 'i32 x=1;\nfn slot()i32&{return x;}\nslot()=7;\nslot()\n', '7\n', 0),
        ('readonly_position', 'i32 x=3;\nfn slot()const i32&{return x;}\nslot()\n', '3\n', 0),
        ('numeric_loop', 'i32 total;\nfor(i32 i=0;i<10;i+=1){total+=i;}\ntotal\n', '45\n', 0),
        ('numeric_reset', 'i32 n;\nwhile(n<3){n+=1;}\n:reset\ni32 n;\nwhile(n<2){n+=1;}\nn\n', '2\n', 0),
        ('foreach_value_copy', 'i32[1] a=[1];\nfor(i32 item:a){item+=2;}\na\nitem\n', '[1]\n3\n', 0),
        ('incomplete', 'fn unfinished() {\n', '', 1),
    ]
    observations = []
    for name, source, expected, status in cases:
        result = subprocess.run([str(binary), str(directory / 'main.y1')], input=source,
                                capture_output=True, encoding='utf-8', timeout=60)
        passed = result.returncode == status and result.stdout == expected
        observations.append({'case': name, 'passed': passed, 'exit': result.returncode,
                             'stdout': result.stdout, 'stderr': result.stderr})
        if not passed:
            print(name, repr(result.stdout), result.stderr)
    report = ROOT / 'build/reports/g1-repl-tests.json'
    report.write_text(json.dumps(observations, ensure_ascii=False, indent=2), encoding='utf-8')
    passed = sum(item['passed'] for item in observations)
    print(f'{passed}/{len(cases)} g1 REPL tests passed')
    raise SystemExit(passed != len(cases))


if __name__ == '__main__':
    main()
