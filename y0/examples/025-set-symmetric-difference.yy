// 有序对称差写入 out。
import sys/io;

fn clear(i32[] a) {
    while (a.len > 0) {
        a.pop();
    }
}

fn set_symmetric_difference(const i32[] a, const i32[] b, i32[] out) {
    clear(out);
    i32 i = 0;
    i32 j = 0;
    while (i < a.len && j < b.len) {
        if (a[i] < b[j]) {
            out.append(a[i]);
            i = i + 1;
        } else if (b[j] < a[i]) {
            out.append(b[j]);
            j = j + 1;
        } else {
            i = i + 1;
            j = j + 1;
        }
    }
    while (i < a.len) {
        out.append(a[i]);
        i = i + 1;
    }
    while (j < b.len) {
        out.append(b[j]);
        j = j + 1;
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

i32[] a = [1, 2, 3, 4];
i32[] b = [3, 4, 5, 6];
i32[] out;
set_symmetric_difference(a, b, out);
print_arr(out);
