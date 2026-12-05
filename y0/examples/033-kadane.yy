// Kadane：最大子段和。空数组不演示；允许全为负。
import sys/io;

fn kadane(const i32[] a) i32 {
    i32 best = a[0];
    i32 cur = a[0];
    for (i32 i = 1; i < a.len; i = i + 1) {
        if (cur > 0) {
            cur = cur + a[i];
        } else {
            cur = a[i];
        }
        if (cur > best) {
            best = cur;
        }
    }
    return best;
}

i32[] a = [-2, 1, -3, 4, -1, 2, 1, -5, 4];
io.out(kadane(a));
io.out("\n");
i32[] b = [-5, -1, -3];
io.out(kadane(b));
io.out("\n");
