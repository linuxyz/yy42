import sys/io

struct A {
    i32 n
}

fn hello(A a) {
    io.out(a.n)
    io.out("\n")
}

struct B {
    A father
}

B b = B{}
b.father.n = 4
hello(b)
