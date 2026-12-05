// 快速幂：计算 base^exp（演示用较小结果，避免 i32 溢出）。
import sys/io;

fn ipow(i32 base, i32 exp) i32 {
    if (exp < 0) {
        return 0;
    }
    i32 result = 1;
    i32 b = base;
    i32 e = exp;
    while (e > 0) {
        if (e % 2 == 1) {
            result = result * b;
        }
        e = e / 2;
        if (e > 0) {
            b = b * b;
        }
    }
    return result;
}

io.out(ipow(2, 10));
io.out("\n");
io.out(ipow(3, 5));
io.out("\n");
io.out(ipow(5, 0));
io.out("\n");
