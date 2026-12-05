// 堆排序：原地升序。
import sys/io;

fn sift_down(i32[] a, i32 start, i32 end) {
    // 在 [0, end) 的堆里，从 start 向下调整。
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

fn heap_sort(i32[] a) {
    i32 n = a.len;
    i32 i = n / 2;
    while (i > 0) {
        i = i - 1;
        sift_down(a, i, n);
    }
    i = n;
    while (i > 1) {
        i = i - 1;
        a[0], a[i] = a[i], a[0];
        sift_down(a, 0, i);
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

i32[] a = [12, 11, 13, 5, 6, 7];
heap_sort(a);
print_arr(a);
