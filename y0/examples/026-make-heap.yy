// make_heap：把数组建成最大堆（原地）。
import sys/io;

fn sift_down(i32[] a, i32 start, i32 end) {
    i32 root = start;
    while (true) {
        i32 child = 2 * root + 1;
        if (child >= end) {
            return;
        }
        if (child + 1 < end && a[child] < a[child + 1]) {
            child = child + 1;
        }
        if (a[root] < a[child]) {
            a[root], a[child] = a[child], a[root];
            root = child;
        } else {
            return;
        }
    }
}

fn make_heap(i32[] a) {
    i32 n = a.len;
    i32 i = n / 2;
    while (i > 0) {
        i = i - 1;
        sift_down(a, i, n);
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

i32[] a = [3, 1, 4, 1, 5, 9, 2, 6];
make_heap(a);
print_arr(a);
