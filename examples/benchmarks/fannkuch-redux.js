/* The Computer Language Benchmarks Game
 * Naive transliteration from Rex Kerr's Scala program, contributed by Isaac Gouy.
 * https://benchmarksgame-team.pages.debian.net/benchmarksgame/program/fannkuchredux-node-8.html
 * See LICENSE.benchmarksgame. Local variables explicitly declared; input checked.
 */
function fannkuch(n) {
    const perm1 = [n];
    for (let i = 0; i < n; i++) perm1[i] = i;
    const perm = [n], count = [n];
    let f = 0, flips = 0, nperm = 0, checksum = 0;
    let i, k, r = n;
    while (r > 0) {
        i = 0;
        while (r !== 1) { count[r - 1] = r; r -= 1; }
        while (i < n) { perm[i] = perm1[i]; i += 1; }
        f = 0; k = perm[0];
        while (k !== 0) {
            i = 0;
            while (2 * i < k) {
                let t = perm[i]; perm[i] = perm[k - i]; perm[k - i] = t; i += 1;
            }
            k = perm[0]; f += 1;
        }
        if (f > flips) flips = f;
        if ((nperm & 1) === 0) checksum += f; else checksum -= f;
        let more = true;
        while (more) {
            if (r === n) { console.log(checksum); return flips; }
            let p0 = perm1[0]; i = 0;
            while (i < r) { let j = i + 1; perm1[i] = perm1[j]; i = j; }
            perm1[r] = p0; count[r] -= 1;
            if (count[r] > 0) more = false; else r += 1;
        }
        nperm += 1;
    }
    return flips;
}
const n = process.argv.length > 2 ? Number(process.argv[2]) : 7;
if (!Number.isInteger(n) || n < 1 || n > 12) throw new Error('n must be in 1..12');
console.log(`Pfannkuchen(${n}) = ${fannkuch(n)}`);
