// 埃氏筛：收集 <= n 的素数到 out。
import sys/io;

fn clear(i32[] a) {
    while (a.len > 0) {
        a.pop();
    }
}

fn sieve(i32 n, i32[] out) {
    clear(out);
    if (n < 2) {
        return;
    }
    bool[] is_prime;
    i32 i = 0;
    for (; i <= n; i = i + 1) {
        is_prime.append(true);
    }
    is_prime[0] = false;
    is_prime[1] = false;
    for (i32 p = 2; p * p <= n; p = p + 1) {
        if (is_prime[p]) {
            for (i32 m = p * p; m <= n; m = m + p) {
                is_prime[m] = false;
            }
        }
    }
    i = 2;
    for (; i <= n; i = i + 1) {
        if (is_prime[i]) {
            out.append(i);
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

i32[] primes;
sieve(30, primes);
print_arr(primes);
