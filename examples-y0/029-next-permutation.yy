// next_permutation：生成下一个升序排列，成功返回 true。
import sys/io;

fn reverse_range(i32[] a, i32 lo, i32 hi) {
    i32 i = lo;
    i32 j = hi - 1;
    while (i < j) {
        a[i], a[j] = a[j], a[i];
        i = i + 1;
        j = j - 1;
    }
}

fn next_permutation(i32[] a) bool {
    if (a.len <= 1) {
        return false;
    }
    i32 i = a.len - 2;
    while (i >= 0 && a[i] >= a[i + 1]) {
        i = i - 1;
    }
    if (i < 0) {
        reverse_range(a, 0, a.len);
        return false;
    }
    i32 j = a.len - 1;
    while (a[j] <= a[i]) {
        j = j - 1;
    }
    a[i], a[j] = a[j], a[i];
    reverse_range(a, i + 1, a.len);
    return true;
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

i32[] a = [1, 2, 3];
print_arr(a);
while (next_permutation(a)) {
    print_arr(a);
}
