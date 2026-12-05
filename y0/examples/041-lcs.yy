// LCS 长度：两个序列的最长公共子序列长度。
import sys/io;

fn max2(i32 a, i32 b) i32 {
    if (a > b) {
        return a;
    }
    return b;
}

fn lcs_len(const i32[] a, const i32[] b) i32 {
    i32 n = a.len;
    i32 m = b.len;
    // dp 行滚动：prev[j], cur[j]，长度 m+1
    i32[] prev;
    i32[] cur;
    i32 j = 0;
    for (; j <= m; j = j + 1) {
        prev.append(0);
        cur.append(0);
    }
    for (i32 i = 1; i <= n; i = i + 1) {
        j = 1;
        for (; j <= m; j = j + 1) {
            if (a[i - 1] == b[j - 1]) {
                cur[j] = prev[j - 1] + 1;
            } else {
                cur[j] = max2(prev[j], cur[j - 1]);
            }
        }
        j = 0;
        for (; j <= m; j = j + 1) {
            prev[j] = cur[j];
            cur[j] = 0;
        }
    }
    return prev[m];
}

i32[] a = [1, 2, 3, 4, 1];
i32[] b = [3, 4, 1, 2, 1, 3];
io.out(lcs_len(a, b));
io.out("\n");
