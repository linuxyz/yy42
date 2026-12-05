// count：统计等于 x 的元素个数。
import sys/io;

fn count(const i32[] a, i32 x) i32 {
    i32 n = 0;
    for (i32 i = 0; i < a.len; i = i + 1) {
        if (a[i] == x) {
            n = n + 1;
        }
    }
    return n;
}

i32[] a = [1, 2, 2, 3, 2, 4];
io.out(count(a, 2));
io.out("\n");
io.out(count(a, 5));
io.out("\n");
