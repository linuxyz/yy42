# The Computer Language Benchmarks Game
# https://benchmarksgame-team.pages.debian.net/benchmarksgame/program/spectralnorm-python3-6.html
# Contributed by Sebastien Loisel; fixed by Isaac Gouy;
# sped up by Josh Goldfoot and Simon Descarpentries;
# list comprehension by Vadim Zelenin; 2to3.
# BSD-3-Clause: see LICENSE.benchmarksgame.
# Kernel retained; add default/validated CLI shared by the three ports.
from math import sqrt
from sys import argv


def eval_A(i, j):
    ij = i + j
    return 1.0 / (ij * (ij + 1) / 2 + i + 1)


def eval_A_times_u(u):
    local_eval_A = eval_A
    return [sum([local_eval_A(i, j) * u_j
                 for j, u_j in enumerate(u)])
            for i in range(len(u))]


def eval_At_times_u(u):
    local_eval_A = eval_A
    return [sum([local_eval_A(j, i) * u_j
                 for j, u_j in enumerate(u)])
            for i in range(len(u))]


def eval_AtA_times_u(u):
    return eval_At_times_u(eval_A_times_u(u))


def spectralnorm(n):
    u = [1] * n
    local_eval_AtA_times_u = eval_AtA_times_u
    for dummy in range(10):
        v = local_eval_AtA_times_u(u)
        u = local_eval_AtA_times_u(v)
    vBv = vv = 0
    for ue, ve in zip(u, v):
        vBv += ue * ve
        vv += ve * ve
    return sqrt(vBv / vv)


if __name__ == '__main__':
    n = int(argv[1]) if len(argv) > 1 else 100
    if not 1 <= n <= 10000:
        raise SystemExit('n must be in 1..10000')
    print('%.9f' % spectralnorm(n))
