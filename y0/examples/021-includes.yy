// includes：有序 a 是否覆盖有序 b 的全部元素（多重集意义下）。
import sys/io;

fn includes(const i32[] a, const i32[] b) bool {
    i32 i = 0;
    i32 j = 0;
    while (i < a.len && j < b.len) {
        if (a[i] < b[j]) {
            i = i + 1;
        } else if (a[i] == b[j]) {
            i = i + 1;
            j = j + 1;
        } else {
            return false;
        }
    }
    return j == b.len;
}

i32[] a = [1, 2, 3, 4, 5, 6];
i32[] b = [2, 4, 6];
i32[] c = [2, 4, 7];
io.out(i32(includes(a, b)));
io.out("\n");
io.out(i32(includes(a, c)));
io.out("\n");
