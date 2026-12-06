"""Differential test of the interpreter's integer storage against Python integers."""
from pathlib import Path
import random
import subprocess
import os
import argparse

ROOT = Path(__file__).resolve().parents[1]


def main():
    rng = random.Random(4242)
    cases = []
    for width in (8, 16, 32, 64, 128, 256):
        boundary = 1 << (width - 1)
        values = [-boundary, -boundary + 1, -1, 0, 1, boundary - 1]
        pairs = [(a, b) for a in values for b in values]
        pairs += [(rng.randrange(-boundary, boundary), rng.randrange(-boundary, boundary)) for _ in range(80)]
        for a, b in pairs:
            cases += [("+", a, b, a + b), ("-", a, b, a - b), ("*", a, b, a * b)]
            if b:
                q = abs(a) // abs(b) * (-1 if (a < 0) != (b < 0) else 1)
                cases += [("/", a, b, q), ("%", a, b, a - q * b)]
            cases += [(f"b&{width}", a, b, a & b), (f"b|{width}", a, b, a | b), (f"b^{width}", a, b, a ^ b)]
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("driver", nargs="?", type=Path, default=ROOT/"build/g0"/("integer_driver.exe" if os.name=="nt" else "integer_driver"))
    driver = parser.parse_args().driver.resolve(strict=True)
    result = subprocess.run([str(driver)], input="".join(f"{op} {a} {b}\n" for op, a, b, _ in cases),
                            encoding="utf-8", capture_output=True, check=True, timeout=90)
    lines = result.stdout.splitlines()
    assert len(lines) == len(cases), (len(lines), len(cases), result.stderr)
    for case, actual in zip(cases, lines):
        assert actual == str(case[3]), (case, actual)
    print(f"{len(cases)} integer differential checks passed")


if __name__ == "__main__":
    main()
