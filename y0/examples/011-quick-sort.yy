// 快速排序：原地升序。辅助函数写在前，避免互相调用。
import sys/io;

fn partition(i32[] a, i32 lo, i32 hi) i32 {
    // 区间 [lo, hi)，枢轴取最后一个元素。
    i32 pivot = a[hi - 1];
    i32 i = lo;
    for (i32 j = lo; j + 1 < hi; j = j + 1) {
        if (a[j] < pivot) {
            a[i], a[j] = a[j], a[i];
            i = i + 1;
        }
    }
    a[i], a[hi - 1] = a[hi - 1], a[i];
    return i;
}

fn quick_sort_range(i32[] a, i32 lo, i32 hi) {
    if (hi - lo <= 1) {
        return;
    }
    i32 p = partition(a, lo, hi);
    quick_sort_range(a, lo, p);
    quick_sort_range(a, p + 1, hi);
}

fn quick_sort(i32[] a) {
    quick_sort_range(a, 0, a.len);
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

i32[] a = [10, 7, 8, 9, 1, 5];
quick_sort(a);
print_arr(a);
