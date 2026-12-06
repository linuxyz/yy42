"""Translate the checked-in Unicode category ranges into Y1 data tables."""
from pathlib import Path
import re

ROOT = Path(__file__).resolve().parents[1]
source = (ROOT/'g0/frontend/unicode.inc').read_text(encoding='utf-8')
text = '// coding: utf-8\n// Generated Unicode category data; matching logic is Y1.\n'
for name in ('letters', 'digits'):
    body = re.search(r'\b'+name+r'\[\] = \{(.*?)\};', source)[1]
    ranges = re.findall(r'\{(\d+),(\d+)\}', body)
    text += f'const i32[{len(ranges)}, 2] _{name} = [\n'
    text += ',\n'.join('    ['+first+', '+last+']' for first,last in ranges)+'\n];\n'
text += '''
fn _contains(const i32[,] ranges, char value) bool {
    if (value == '') { return false; }
    i32 code = i32(ord(value));
    i32 low;
    i32 high = ranges[].len - 1;
    while (low <= high) {
        i32 middle = low + (high - low) / 2;
        if (code < ranges[middle, 0]) { high = middle - 1; }
        else if (code > ranges[middle, 1]) { low = middle + 1; }
        else { return true; }
    }
    return false;
}
fn is_letter(char value) bool { return _contains(_letters, value); }
fn is_digit(char value) bool { return _contains(_digits, value); }
'''
output = ROOT/'g1/src/unicode.y1'
output.parent.mkdir(parents=True,exist_ok=True)
output.write_text(text,encoding='utf-8')
print(output)
