// KMP：在 text 中查找 pattern，匹配起始下标写入 out。操作 u8[]。
import sys/io;

fn kmp_build(const u8[] pat, i32[] lps) {
    while (lps.len > 0) {
        lps.pop();
    }
    i32 i = 0;
    for (; i < pat.len; i = i + 1) {
        lps.append(0);
    }
    i32 len = 0;
    i = 1;
    while (i < pat.len) {
        if (pat[i] == pat[len]) {
            len = len + 1;
            lps[i] = len;
            i = i + 1;
        } else if (len != 0) {
            len = lps[len - 1];
        } else {
            lps[i] = 0;
            i = i + 1;
        }
    }
}

fn kmp_search(const u8[] text, const u8[] pat, i32[] out) {
    while (out.len > 0) {
        out.pop();
    }
    if (pat.len == 0) {
        return;
    }
    i32[] lps;
    kmp_build(pat, lps);
    i32 i = 0;
    i32 j = 0;
    while (i < text.len) {
        if (text[i] == pat[j]) {
            i = i + 1;
            j = j + 1;
            if (j == pat.len) {
                out.append(i - j);
                j = lps[j - 1];
            }
        } else if (j != 0) {
            j = lps[j - 1];
        } else {
            i = i + 1;
        }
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

// "ababcabab" 与 "abab" 的 UTF-8 字节
u8[] text = u8[]("ababcabab");
u8[] pat = u8[]("abab");
i32[] hits;
kmp_search(text, pat, hits);
print_arr(hits);
