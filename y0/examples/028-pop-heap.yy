// pop_heap：把堆顶换到末尾并缩小堆区间；调用方再 pop 去掉末尾。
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

fn pop_heap(i32[] a) {
    if (a.len == 0) {
        return;
    }
    a[0], a[a.len - 1] = a[a.len - 1], a[0];
    sift_down(a, 0, a.len - 1);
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

i32[] a = [9, 5, 6, 2, 3];
make_heap(a);
pop_heap(a);
i32 top = a.pop();
io.out(top);
io.out("\n");
print_arr(a);
