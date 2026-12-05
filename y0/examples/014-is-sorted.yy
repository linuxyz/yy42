// 判断是否非严格升序。
import sys/io;

fn is_sorted(const i32[] a) bool {
    for (i32 i = 1; i < a.len; i = i + 1) {
        if (a[i - 1] > a[i]) {
            return false;
        }
    }
    return true;
}

i32[] a = [1, 2, 2, 5];
i32[] b = [1, 3, 2];
io.out(i32(is_sorted(a)));
io.out("\n");
io.out(i32(is_sorted(b)));
io.out("\n");
