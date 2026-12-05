// lower_bound：第一个 >= x 的位置；若都更小则返回 a.len。
import sys/io;

fn lower_bound(const i32[] a, i32 x) i32 {
    i32 lo = 0;
    i32 hi = a.len;
    while (lo < hi) {
        i32 mid = lo + (hi - lo) / 2;
        if (a[mid] < x) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    return lo;
}

i32[] a = [1, 3, 3, 5, 7, 9];
io.out(lower_bound(a, 3));
io.out("\n");
io.out(lower_bound(a, 4));
io.out("\n");
io.out(lower_bound(a, 10));
io.out("\n");
