// find：线性查找，返回首次下标；未找到返回 a.len。
import sys/io;

fn find(const i32[] a, i32 x) i32 {
    for (i32 i = 0; i < a.len; i = i + 1) {
        if (a[i] == x) {
            return i;
        }
    }
    return a.len;
}

i32[] a = [10, 20, 30, 20];
io.out(find(a, 20));
io.out("\n");
io.out(find(a, 40));
io.out("\n");
