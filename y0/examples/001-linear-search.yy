// 线性查找：返回首次出现的下标；未找到返回 a.len（不用 -1）。
import sys/io;

fn linear_search(const i32[] a, i32 x) i32 {
    for (i32 i = 0; i < a.len; i = i + 1) {
        if (a[i] == x) {
            return i;
        }
    }
    return a.len;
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

i32[] a = [3, 1, 4, 1, 5, 9];
print_arr(a);
io.out("find 4 -> ");
io.out(linear_search(a, 4));
io.out("\n");
io.out("find 2 -> ");
io.out(linear_search(a, 2));
io.out(" (len=");
io.out(a.len);
io.out(")\n");
