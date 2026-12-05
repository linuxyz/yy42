// minmax：返回 (最小值, 最大值)。空数组是运行时错误，演示里保证非空。
import sys/io;

fn minmax(const i32[] a) (i32, i32) {
    i32 lo = a[0];
    i32 hi = a[0];
    for (i32 i = 1; i < a.len; i = i + 1) {
        if (a[i] < lo) {
            lo = a[i];
        }
        if (a[i] > hi) {
            hi = a[i];
        }
    }
    return lo, hi;
}

i32[] a = [3, 1, 4, 1, 5, 9, 2];
i32 lo = 0;
i32 hi = 0;
lo, hi = minmax(a);
io.out(lo);
io.out(" ");
io.out(hi);
io.out("\n");
