/* Serial Node.js #5 kernel: Andrey Filatkin, based on Oleg Mazurov's Go code.
 * https://benchmarksgame-team.pages.debian.net/benchmarksgame/program/fannkuchredux-node-5.html
 * BSD-3-Clause: see LICENSE.benchmarksgame. Worker scheduling is excluded here.
 */
function chunk(n, begin, end, fact) {
    const p = Array(n).fill(0), pp = Array(n).fill(0), count = Array(n).fill(0);
    for (let i = 0; i < n; ++i) p[i] = i;
    let index = begin;
    for (let i = n - 1; i > 0; --i) {
        const digit = Math.trunc(index / fact[i]); count[i] = digit; index %= fact[i];
        for (let j = 0; j < n; ++j) pp[j] = p[j];
        for (let j = 0; j <= i; ++j) p[j] = pp[j + digit <= i ? j + digit : j + digit - i - 1];
    }
    let maximum = 0, checksum = 0; index = begin;
    for (let sign = begin % 2 === 0; ; sign = !sign) {
        let first = p[0];
        if (first !== 0) {
            let flips = 1;
            if (p[first] !== 0) {
                for (let j = 1; j < n; ++j) pp[j] = p[j];
                let leading = first;
                while (true) {
                    ++flips;
                    let low = 1, high = leading - 1;
                    while (low < high) {
                        const swap = pp[low]; pp[low] = pp[high]; pp[high] = swap; ++low; --high;
                    }
                    const next = pp[leading]; pp[leading] = leading; leading = next;
                    if (pp[leading] === 0) break;
                }
            }
            if (flips > maximum) maximum = flips;
            checksum += sign ? flips : -flips;
        }
        ++index;
        if (index === end) return [checksum, maximum];
        if (sign) { p[0] = p[1]; p[1] = first; }
        else {
            const temporary = p[1]; p[1] = p[2]; p[2] = temporary;
            for (let k = 2; ; ++k) {
                if (++count[k] <= k) break;
                count[k] = 0;
                for (let j = 0; j <= k; ++j) p[j] = p[j + 1];
                p[k + 1] = first; first = p[0];
            }
        }
    }
}
function fannkuch(n, chunks) {
    if (n === 1) return [0, 0];
    const fact = [1]; for (let i = 1; i <= n; ++i) fact[i] = fact[i - 1] * i;
    let size = Math.ceil(fact[n] / chunks); size += size % 2;
    let checksum = 0, maximum = 0;
    for (let begin = 0; begin < fact[n]; begin += size) {
        const [partial, flips] = chunk(n, begin, Math.min(begin + size, fact[n]), fact);
        checksum += partial; if (flips > maximum) maximum = flips;
    }
    return [checksum, maximum];
}
const n = Number(process.argv[2] || 7), chunks = Number(process.argv[3] || 1);
if (!Number.isInteger(n) || n < 1 || n > 12 || !Number.isInteger(chunks) || chunks < 1) throw new Error('invalid input');
const [checksum, maximum] = fannkuch(n, chunks);
console.log(`${checksum}\nPfannkuchen(${n}) = ${maximum}`);
