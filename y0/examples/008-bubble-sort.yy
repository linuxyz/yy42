// 冒泡排序：原地升序。
import sys/io;

fn bubble_sort(i32[] a) {
    i32 n = a.len;
    for (i32 i = 0; i < n; i = i + 1) {
        for (i32 j = 0; j + 1 < n - i; j = j + 1) {
            if (a[j] > a[j + 1]) {
                a[j], a[j + 1] = a[j + 1], a[j];
            }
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

i32[] a = [5, 1, 4, 2, 8];
bubble_sort(a);
print_arr(a);
