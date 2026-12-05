// 原地左旋 k 位（k 按长度取模）。
import sys/io;

fn reverse_range(i32[] a, i32 lo, i32 hi) {
    i32 i = lo;
    i32 j = hi - 1;
    while (i < j) {
        a[i], a[j] = a[j], a[i];
        i = i + 1;
        j = j - 1;
    }
}

fn rotate_left(i32[] a, i32 k) {
    i32 n = a.len;
    if (n == 0) {
        return;
    }
    k = k % n;
    if (k < 0) {
        k = k + n;
    }
    if (k == 0) {
        return;
    }
    reverse_range(a, 0, k);
    reverse_range(a, k, n);
    reverse_range(a, 0, n);
}

fn print_arr(const i32[] a) {
    io.out("[");
    for (i32 i = 0; i < a.len; i = i + 1) {
        if (i != 0) {
            io.out(" ");
        }
        io.out(a[i]);
    }
    io.out("]\n");
}

i32[] a = [0, 1, 2, 3, 4, 5, 6];
rotate_left(a, 2);
print_arr(a);
