# Serial Node.js #5 kernel: Andrey Filatkin / Oleg Mazurov.
# BSD-3-Clause: see LICENSE.benchmarksgame. Same scalar loops, no slicing shortcuts.
import sys


def chunk(n, begin, end, fact):
    p = list(range(n))
    pp = [0] * n
    count = [0] * n
    index = begin
    for i in range(n - 1, 0, -1):
        digit = index // fact[i]
        count[i] = digit
        index %= fact[i]
        for j in range(n):
            pp[j] = p[j]
        for j in range(i + 1):
            p[j] = pp[j + digit if j + digit <= i else j + digit - i - 1]
    maximum = checksum = 0
    index = begin
    sign = begin % 2 == 0
    while True:
        first = p[0]
        if first != 0:
            flips = 1
            if p[first] != 0:
                for j in range(1, n):
                    pp[j] = p[j]
                leading = first
                while True:
                    flips += 1
                    low, high = 1, leading - 1
                    while low < high:
                        swap = pp[low]
                        pp[low] = pp[high]
                        pp[high] = swap
                        low += 1
                        high -= 1
                    next_value = pp[leading]
                    pp[leading] = leading
                    leading = next_value
                    if pp[leading] == 0:
                        break
            maximum = max(maximum, flips)
            checksum += flips if sign else -flips
        index += 1
        if index == end:
            return checksum, maximum
        if sign:
            p[0] = p[1]
            p[1] = first
        else:
            temporary = p[1]
            p[1] = p[2]
            p[2] = temporary
            k = 2
            while True:
                count[k] += 1
                if count[k] <= k:
                    break
                count[k] = 0
                for j in range(k + 1):
                    p[j] = p[j + 1]
                p[k + 1] = first
                first = p[0]
                k += 1
        sign = not sign


def fannkuch(n, chunks):
    if n == 1:
        return 0, 0
    fact = [1]
    for i in range(1, n + 1):
        fact.append(fact[-1] * i)
    size = (fact[n] + chunks - 1) // chunks
    size += size % 2
    checksum = maximum = 0
    for begin in range(0, fact[n], size):
        partial, flips = chunk(n, begin, min(begin + size, fact[n]), fact)
        checksum += partial
        maximum = max(maximum, flips)
    return checksum, maximum


n = int(sys.argv[1]) if len(sys.argv) > 1 else 7
chunks = int(sys.argv[2]) if len(sys.argv) > 2 else 1
if not 1 <= n <= 12 or chunks < 1:
    raise ValueError('invalid input')
checksum, maximum = fannkuch(n, chunks)
print('%i\nPfannkuchen(%i) = %i' % (checksum, n, maximum))
