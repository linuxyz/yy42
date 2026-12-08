"""Validate the Y2 TreeMap algorithm using explicit concrete Y0 specializations.

This is a fixture adapter, not a Y2 compiler: only the exact type applications
and subscript statements in treemap_demo.y2 are expanded. No g0/g1 changes.
"""

from pathlib import Path
import argparse
import re
import subprocess
import tempfile


ROOT = Path(__file__).resolve().parents[1]


def specialize(source, key, value, suffix):
    source = source.replace("_RbNode!(K, V)", "_RbNode" + suffix)
    source = source.replace("TreeMap!(K, V)", "TreeMap" + suffix)
    source = re.sub(r"\bK\b", key, source)
    return re.sub(r"\bV\b", value, source)


STRESS = r'''
fn compareInt(const i32 a, const i32 b) i32 {
    if (a < b) { return -1; }
    if (a > b) { return 1; }
    return 0;
}

fn verify(TreeMapInt tree, const bool[] present, const i32[] values) {
    tree.validate();
    i32[*] ordered = tree.keys();
    i32 position = 0;
    for (i32 k = 0; k < present.len; k += 1) {
        assert(tree.contains(k) == present[k]);
        if (present[k]) {
            assert(ordered[position] == k);
            assert(tree.__idx(k) == values[k]);
            position += 1;
        }
    }
    assert(position == tree.size() && position == ordered.len);
}

// The target location is obtained before RHS, which rotates/inserts/removes.
fn mutate(TreeMapInt tree) i32 {
    tree.at(200) = 200;
    tree.at(300) = 300;
    assert(tree.remove(10));
    return 77;
}

TreeMapInt stable = new TreeMapInt();
stable.init(compareInt);
stable.at(20) = 20;
stable.at(10) = 10;
stable.at(30) = 30;
stable.at(25) = 25;
stable.at(40) = 40;
stable.__at(25) = mutate(stable);
assert(stable.get(25) == 77);
stable.validate();

// Remove a two-child node while a successor value location is already bound.
fn removeParent(TreeMapInt tree) i32 {
    assert(tree.remove(20));
    return 88;
}
TreeMapInt successor = new TreeMapInt();
successor.init(compareInt);
successor.at(20) = 20;
successor.at(10) = 10;
successor.at(30) = 30;
successor.at(25) = 25;
successor.at(40) = 40;
successor.__at(25) = removeParent(successor);
assert(successor.get(25) == 88);
successor.validate();

TreeMapInt tree = new TreeMapInt();
tree.init(compareInt);
bool[64] present;
i32[64] values;
verify(tree, present, values);

// Ascending/descending insertion and deletion exercise both fixup directions.
for (i32 phase = 0; phase < 4; phase += 1) {
    for (i32 i = 0; i < 64; i += 1) {
        i32 k = phase % 2 == 0 ? i : 63 - i;
        tree.__at(k) = i + 1;
        present[k] = true;
        values[k] = i + 1;
        verify(tree, present, values);
    }
    for (i32 j = 0; j < 64; j += 1) {
        i32 deleted = phase < 2 ? j : 63 - j;
        assert(tree.remove(deleted));
        assert(!tree.remove(deleted));
        present[deleted] = false;
        verify(tree, present, values);
    }
}

// Deterministic mixed operations checked against independent fixed arrays.
i32 state = 17;
for (i32 step = 0; step < 1500; step += 1) {
    state = (state * 25173 + 13849) % 65536;
    i32 selected = state % 64;
    i32 operation = (state / 64) % 4;
    if (operation == 0) {
        assert(tree.remove(selected) == present[selected]);
        present[selected] = false;
    } else if (operation == 1) {
        assert(tree.getOr(selected, -1) == (present[selected] ? values[selected] : -1));
    } else {
        tree.__at(selected) = step;
        present[selected] = true;
        values[selected] = step;
    }
    verify(tree, present, values);
}
for (i32 last = 0; last < 64; last += 1) {
    assert(tree.remove(last) == present[last]);
    present[last] = false;
    verify(tree, present, values);
}
out("TreeMap invariant and reference checks ok\n");
'''


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--interpreter", type=Path, default=ROOT / "build/g0/y1-g0.exe")
    args = parser.parse_args()
    source = (ROOT / "examples/y2/treemap.y2").read_text(encoding="utf-8")
    demo = (ROOT / "examples/y2/treemap_demo.y2").read_text(encoding="utf-8")
    demo = demo.replace("import ./treemap;", "")
    demo = demo.replace("treemap.TreeMap!(str, i32)", "TreeMapText")
    # Expand only these fixture statements; assert every expected occurrence.
    demo, writes = re.subn(r'counts\[([^\]\n]+)\](\s*(?:\+=|=(?!=)))', r'counts.__at(\1)\2', demo)
    demo, reads = re.subn(r'counts\[([^\]\n]+)\]', r'counts.__idx(\1)', demo)
    assert (writes, reads) == (6, 2), (writes, reads)
    concrete = specialize(source, "str", "i32", "Text") + "\n" + demo
    concrete += "\n" + specialize(source, "i32", "i32", "Int") + "\n" + STRESS
    with tempfile.TemporaryDirectory(prefix="yy42-treemap-") as directory:
        fixture = Path(directory) / "treemap.y0"
        fixture.write_text(concrete, encoding="utf-8")
        result = subprocess.run([str(args.interpreter.resolve()), str(fixture)],
                                capture_output=True, text=True, timeout=180)
        print(result.stdout, end="")
        print(result.stderr, end="")
        if result.returncode:
            raise SystemExit(result.returncode)
        # Removing the same key during RHS must invalidate the saved target,
        # even if a new entry with that key is inserted before the final write.
        invalid = specialize(source, "i32", "i32", "Int") + r'''
fn compareInt(const i32 a, const i32 b) i32 {
    return a < b ? -1 : (a > b ? 1 : 0);
}
fn replace(TreeMapInt tree) i32 {
    assert(tree.remove(1));
    tree.at(1) = 9;
    return 7;
}
TreeMapInt tree = new TreeMapInt();
tree.init(compareInt);
tree.at(1) = 3;
tree.__at(1) = replace(tree);
out("ERROR: stale write succeeded\n");
'''
        fixture.write_text(invalid, encoding="utf-8")
        failed = subprocess.run([str(args.interpreter.resolve()), str(fixture)],
                                capture_output=True, text=True, timeout=30)
        if failed.returncode != 1 or "error:" not in failed.stderr or "ERROR:" in failed.stdout:
            raise AssertionError(f"Expected invalid location failure: {failed}")
        print("TreeMap deleted-position check ok (expected runtime error)")


if __name__ == "__main__":
    main()
