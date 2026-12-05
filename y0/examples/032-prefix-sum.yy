// 原地前缀和：a[i] <- a[0]+...+a[i]。
import sys/io;

fn prefix_sum(i32[] a) {
    for (i32 i = 1; i < a.len; i = i + 1) {
        a[i] = a[i] + a[i - 1];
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

i32[] a = [1, 2, 3, 4, 5];
prefix_sum(a);
print_arr(a);
