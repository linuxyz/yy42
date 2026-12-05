// 按 < pivot 划分，返回分界下标（左侧均 < pivot）。
import sys/io;

fn partition_by(i32[] a, i32 pivot) i32 {
    i32 i = 0;
    for (i32 j = 0; j < a.len; j = j + 1) {
        if (a[j] < pivot) {
            a[i], a[j] = a[j], a[i];
            i = i + 1;
        }
    }
    return i;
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
i32 mid = partition_by(a, 5);
io.out(mid);
io.out("\n");
print_arr(a);
