// nth_element：使 a[n] 成为排序后该位置的值；左侧 <=，右侧 >=。
import sys/io;

fn partition_range(i32[] a, i32 lo, i32 hi) i32 {
    i32 pivot = a[hi - 1];
    i32 i = lo;
    for (i32 j = lo; j + 1 < hi; j = j + 1) {
        if (a[j] < pivot) {
            a[i], a[j] = a[j], a[i];
            i = i + 1;
        }
    }
    a[i], a[hi - 1] = a[hi - 1], a[i];
    return i;
}

fn nth_element(i32[] a, i32 n) {
    i32 lo = 0;
    i32 hi = a.len;
    while (lo < hi) {
        i32 p = partition_range(a, lo, hi);
        if (p == n) {
            return;
        }
        if (p < n) {
            lo = p + 1;
        } else {
            hi = p;
        }
    }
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

i32[] a = [9, 3, 7, 1, 8, 2, 5];
nth_element(a, 3);
io.out(a[3]);
io.out("\n");
print_arr(a);
