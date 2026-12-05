// 去掉相邻重复（调用前应已排序）。返回新长度，多余尾部 pop 掉。
import sys/io;

fn unique(i32[] a) i32 {
    if (a.len == 0) {
        return 0;
    }
    i32 w = 1;
    for (i32 i = 1; i < a.len; i = i + 1) {
        if (a[i] != a[w - 1]) {
            a[w] = a[i];
            w = w + 1;
        }
    }
    while (a.len > w) {
        a.pop();
    }
    return w;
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

i32[] a = [1, 1, 2, 2, 2, 3, 3, 4];
i32 n = unique(a);
io.out(n);
io.out("\n");
print_arr(a);
