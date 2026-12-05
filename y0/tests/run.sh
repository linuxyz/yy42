#!/bin/sh
# Run the y0 tests. Usage: tests/run.sh /path/to/yy0
set -u
bin=${1:-./yy0}
case $bin in
    /*) YY0=$bin ;;
    *) YY0=$(CDPATH= cd -- "$(dirname "$bin")" && pwd)/$(basename "$bin") ;;
esac
ROOT=$(CDPATH= cd -- "$(dirname "$0")/../.." && pwd)
cd "$ROOT" || exit 1
fail=0

run_pass() {
    src=$1
    base=${src%.yy}
    set --
    if [ -f "$base.args" ]; then
        # shell words in the args file, one line
        set -- $(cat "$base.args")
    fi
    "$YY0" "$src" "$@" >"$base.actual" 2>"$base.stderr"
    rc=$?
    if [ "$rc" -ne 0 ]; then
        echo "FAIL $src exit $rc"
        cat "$base.stderr"
        fail=1
        rm -f "$base.actual" "$base.stderr"
        return
    fi
    if [ -s "$base.stderr" ]; then
        echo "FAIL $src unexpected stderr"
        cat "$base.stderr"
        fail=1
    fi
    if [ ! -f "$base.out" ]; then
        echo "FAIL $src missing expected output $base.out"
        fail=1
    elif ! cmp -s "$base.out" "$base.actual"; then
        echo "FAIL $src stdout"
        diff -u "$base.out" "$base.actual" || true
        fail=1
    fi
    rm -f "$base.actual" "$base.stderr"
}

run_fail() {
    src=$1
    base=${src%.yy}
    "$YY0" "$src" >"$base.stdout" 2>"$base.stderr"
    rc=$?
    if [ "$rc" -eq 0 ]; then
        echo "FAIL $src expected a non-zero exit"
        fail=1
    fi
    if [ -s "$base.stdout" ]; then
        echo "FAIL $src produced stdout"
        cat "$base.stdout"
        fail=1
    fi
    if ! grep -q "error:" "$base.stderr"; then
        echo "FAIL $src stderr has no error line"
        cat "$base.stderr"
        fail=1
    fi
    rm -f "$base.stdout" "$base.stderr"
}

for f in y0/tests/pass/*.yy y0/examples/*.yy; do
    run_pass "$f"
done
for f in y0/tests/fail/*.yy; do
    run_fail "$f"
done

if [ "$fail" -ne 0 ]; then
    echo "tests failed"
    exit 1
fi
echo "tests passed"
