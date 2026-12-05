// 插入排序：原地升序。
import sys/io;

fn insertion_sort(i32[] a) {
    for (i32 i = 1; i < a.len; i = i + 1) {
        i32 key = a[i];
        i32 j = i - 1;
        while (j >= 0 && a[j] > key) {
            a[j + 1] = a[j];
            j = j - 1;
        }
        a[j + 1] = key;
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

i32[] a = [9, 3, 7, 1, 8, 2];
insertion_sort(a);
print_arr(a);
