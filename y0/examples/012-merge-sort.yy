// 归并排序：原地写回；合并时用临时数组。
import sys/io;

fn merge_range(i32[] a, i32 lo, i32 mid, i32 hi) {
    i32[] left;
    i32[] right;
    // 名字属于整个函数，循环变量只声明一次。
    i32 i = lo;
    for (; i < mid; i = i + 1) {
        left.append(a[i]);
    }
    i = mid;
    for (; i < hi; i = i + 1) {
        right.append(a[i]);
    }
    i = 0;
    i32 j = 0;
    i32 k = lo;
    while (i < left.len && j < right.len) {
        if (left[i] <= right[j]) {
            a[k] = left[i];
            i = i + 1;
        } else {
            a[k] = right[j];
            j = j + 1;
        }
        k = k + 1;
    }
    while (i < left.len) {
        a[k] = left[i];
        i = i + 1;
        k = k + 1;
    }
    while (j < right.len) {
        a[k] = right[j];
        j = j + 1;
        k = k + 1;
    }
}

fn merge_sort_range(i32[] a, i32 lo, i32 hi) {
    if (hi - lo <= 1) {
        return;
    }
    i32 mid = lo + (hi - lo) / 2;
    merge_sort_range(a, lo, mid);
    merge_sort_range(a, mid, hi);
    merge_range(a, lo, mid, hi);
}

fn merge_sort(i32[] a) {
    merge_sort_range(a, 0, a.len);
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

i32[] a = [38, 27, 43, 3, 9, 82, 10];
merge_sort(a);
print_arr(a);
