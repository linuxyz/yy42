// LIS 长度：最长严格上升子序列（耐心排序 / tails）。
import sys/io;

fn lower_bound(const i32[] a, i32 x) i32 {
    i32 lo = 0;
    i32 hi = a.len;
    while (lo < hi) {
        i32 mid = lo + (hi - lo) / 2;
        if (a[mid] < x) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    return lo;
}

fn lis_len(const i32[] a) i32 {
    i32[] tails;
    for (i32 i = 0; i < a.len; i = i + 1) {
        i32 x = a[i];
        i32 pos = lower_bound(tails, x);
        if (pos == tails.len) {
            tails.append(x);
        } else {
            tails[pos] = x;
        }
    }
    return tails.len;
}

i32[] a = [10, 9, 2, 5, 3, 7, 101, 18];
io.out(lis_len(a));
io.out("\n");
