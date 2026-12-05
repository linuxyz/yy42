// 二分查找：有序数组中是否存在 x。返回 bool（失败不用 -1）。
import sys/io;

fn binary_search(const i32[] a, i32 x) bool {
    i32 lo = 0;
    i32 hi = a.len;
    while (lo < hi) {
        i32 mid = lo + (hi - lo) / 2;
        if (a[mid] == x) {
            return true;
        }
        if (a[mid] < x) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    return false;
}

i32[] a = [1, 3, 4, 5, 9, 12, 18];
io.out("has 5? ");
io.out(i32(binary_search(a, 5)));
io.out("\n");
io.out("has 7? ");
io.out(i32(binary_search(a, 7)));
io.out("\n");
