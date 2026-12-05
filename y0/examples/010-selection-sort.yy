// 选择排序：原地升序。
import sys/io;

fn selection_sort(i32[] a) {
    for (i32 i = 0; i < a.len; i = i + 1) {
        i32 best = i;
        for (i32 j = i + 1; j < a.len; j = j + 1) {
            if (a[j] < a[best]) {
                best = j;
            }
        }
        if (best != i) {
            a[i], a[best] = a[best], a[i];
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

i32[] a = [64, 25, 12, 22, 11];
selection_sort(a);
print_arr(a);
