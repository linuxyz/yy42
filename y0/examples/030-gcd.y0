// 欧几里得最大公约数。演示用非负整数，避免负数取余歧义。
import sys/io;

fn gcd(i32 a, i32 b) i32 {
    while (b != 0) {
        i32 t = a % b;
        a = b;
        b = t;
    }
    if (a < 0) {
        return -a;
    }
    return a;
}

io.out(gcd(48, 18));
io.out("\n");
io.out(gcd(7, 0));
io.out("\n");
