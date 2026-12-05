// 原地反转。
import sys/io;

fn reverse(i32[] a) {
    i32 i = 0;
    i32 j = a.len - 1;
    while (i < j) {
        a[i], a[j] = a[j], a[i];
        i = i + 1;
        j = j - 1;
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

i32[] a = [1, 2, 3, 4, 5];
reverse(a);
print_arr(a);
