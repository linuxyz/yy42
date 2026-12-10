"""Compare TinyCC memory and native execution with the g0 interpreter."""

import argparse
import os
from pathlib import Path
import shutil
import subprocess
import sys
from uuid import uuid4

ROOT = Path(__file__).resolve().parents[1]
SUFFIX = '.exe' if os.name == 'nt' else ''


def run(*args):
    return subprocess.run(args, capture_output=True, timeout=30)


def require(result, status, stdout):
    actual = (result.returncode, result.stdout.replace(b'\r\n', b'\n'))
    assert actual == (status, stdout), (result.args, actual, result.stderr)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--g0', type=Path, default=ROOT / f'build/g0/y1-g0{SUFFIX}')
    parser.add_argument('--g0x', type=Path, default=ROOT / f'build/g0x/y1-g0x{SUFFIX}')
    args = parser.parse_args()
    scratch = (ROOT / 'build/tests').resolve()
    scratch.mkdir(parents=True, exist_ok=True)
    path = scratch / f'g0x-{uuid4().hex}'
    path.mkdir()
    try:
        plugin = path / ('y1_sample.dll' if os.name == 'nt' else 'liby1_sample.so')
        plugin_source = path / 'plugin.y1'
        plugin_source.write_text('''i32 counter = 10;
struct Point { i32 x; i64 _private = 40; const i32 y = 2; };
struct _Hidden { i32 value; };
struct Unused { i32 value; };
class Counter {
    struct Nested { i32 value; };
    struct UnusedNested { i32 value; };
    struct _HiddenNested { i32 value; };
    i32 value;
    Nested nested;
    i32 _private = 40;
    fn read() i32 { return value; }
    fn read(i32 offset) i32 { return value + offset; }
    fn _secret() i32 { return value; }
    ~Counter() {}
};
fn point(i32 x) Point { return Point{x:x}; }
fn sum(const Point p) i64 { return p.x + p.y + p._private; }
fn change(Point p) { p.x = 7; }
fn makeCounter() Counter { return new Counter(value:3); }
fn readCounter(Counter c) i32 { return c.read(); }
fn locateNil() Counter { return nil; }
fn isNil(Counter c) bool { return c == nil; }
fn add(i32 n) i32 { counter += n; return counter; }
fn add(i64 n) i64 { return n + 100; }
fn fill(const f64[] xs, f64[] ys) {
    for (i32 i = 0; i < xs.len; i += 1) { ys[i] = xs[i] * 2.0; }
}
fn fail() { assert(false, "plugin error"); }
''', encoding='utf-8')
        require(run(args.g0x, '--shared', '--module', 'ext/sample', '-o', plugin, plugin_source), 0, b'')
        require(run(sys.executable, ROOT / 'tools/test_g0x_plugin.py', plugin), 0, b'')

        entry = path / 'entry.y1'
        binary = path / f'program{SUFFIX}'
        (path / 'helper.y1').write_text('''fn sum(const i32[] values) i32 {
    i32 total;
    for (i32 value : values) { total += value; }
    return total;
}
''', encoding='utf-8')
        entry.write_text('''import ./helper;
i32[*] values = [4, 5];
values.append(6);
assert(helper.sum(values) == 15);
out($1);
out("\\n");
if ($1 == "bounds") { out(values[values.len]); }
''', encoding='utf-8')
        require(run(args.g0x, '--native', '-o', binary, entry), 0, b'')
        for argument, status in [('works', 0), ('你好', 0), ('bounds', 1)]:
            expected = (argument + '\n').encode()
            for command in [(args.g0, entry), (args.g0x, entry), (binary,)]:
                result = run(*command, argument)
                require(result, status, expected)
                if status:
                    assert b'entry.y1:7:' in result.stderr and b'out of bounds' in result.stderr, result.stderr
        invalid = path / 'invalid.y1'
        invalid.write_text('i32 value = "text";\n', encoding='utf-8')
        reference = run(args.g0, invalid)
        actual = run(args.g0x, invalid)
        require(reference, 1, b'')
        require(actual, 1, b'')
        assert reference.stderr == actual.stderr, (reference.stderr, actual.stderr)
        scalar = path / 'scalar.y1'
        scalar.write_text('fn add(i32 a, i32 b) i32 { return a + b; }\nout(add(19, 23));\n', encoding='utf-8')
        direct = path / f'scalar{SUFFIX}'
        require(run(args.g0x, scalar), 0, b'42')
        require(run(args.g0x, '--native', '-o', direct, scalar), 0, b'')
        require(run(direct), 0, b'42')
        rejected = run(args.g0x, '--native', '-o', direct, scalar)
        require(rejected, 1, b'')
        assert b'output already exists' in rejected.stderr, rejected.stderr
        require(run(direct), 0, b'42')
        (path / 'records.y1').write_text('''// coding: utf-8
struct Sample { i64 value; str label; }
class Item { i32 value; }
fn addSigned(i64[*] values) { values.append(-42i64); }
fn shrinkSigned(const i64[] view, i64[*] values) i32 { values.pop(); return view.len; }
fn addUnsigned(u64[*] values) { values.append(18446744073709551615u64); }
fn addRecord(Sample[*] values) { values.append(Sample{value: 42i64, label: "😀"}); }
fn addItem(Item[*] values) { values.append(new Item(value: 42)); }
''', encoding='utf-8')
        typed = path / 'typed.y1'
        typed.write_text(r'''// coding: utf-8
import ./records;
i64[*] signedValues;
u64[*] unsignedValues;
records.Sample[*] samples;
records.Item[*] items;
records.addSigned(signedValues);
records.addUnsigned(unsignedValues);
records.addRecord(samples);
records.addItem(items);
assert(signedValues[0] == -42i64);
assert(records.shrinkSigned(signedValues, signedValues) == 0);
assert(unsignedValues[0] == 18446744073709551615u64);
assert(samples[0].value == 42i64 && samples[0].label.len == 2);
records.Item[*] copy = items;
records.Item kept = items.pop();
assert(items.len == 0 && kept.value == 42 && copy[0].value == 42);
bool[*] flags = [true, false];
assert(!flags.pop());
char[*] chars = ['字'];
char[1] emptyChars;
assert(chars[0] == '字' && emptyChars[0] == '');
f32[*] single = [0.5f32];
f64[*] doublePrecision = [0.25f64];
assert(single[0] == 0.5f32 && doublePrecision[0] == 0.25f64);
str[*] words = ["\0😀"];
assert(words[0].len == 3 && words[0] == "\0😀");
out(samples[0].label);
''', encoding='utf-8')
        compiler = args.g0.parent / f'y1-g0c{SUFFIX}'
        bundle = path / 'typed-c'
        require(run(compiler, '--emit-c', '-o', bundle, typed), 0, b'')
        sources = [file.read_text(encoding='utf-8') for file in bundle.rglob('*.c')]
        assert len(sources) == 3 and all('YValue' not in source and 'YCell' not in source for source in sources)
        assert 'typedef const uint16_t *Y1DirectStr;' in (bundle / '_program.h').read_text(encoding='utf-8')
        typed_native = path / f'typed{SUFFIX}'
        typed_c11 = path / f'typed-c11{SUFFIX}'
        require(run(args.g0x, '--native', '-o', typed_native, typed), 0, b'')
        require(run(compiler, '-O0', '-o', typed_c11, typed), 0, b'')
        for command in [(args.g0, typed), (args.g0x, typed), (typed_native,), (typed_c11,)]:
            require(run(*command), 0, '😀'.encode())
        require(run(args.g0x, ROOT / 'examples/language/array_views.y1'), 0, b'ok\n')
        print('g0x memory and native execution match g0 for modules, dyn arrays, views, and diagnostics')
    finally:
        if path.resolve().parent == scratch:
            shutil.rmtree(path)


if __name__ == '__main__':
    main()
