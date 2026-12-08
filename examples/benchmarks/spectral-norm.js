// Port of Benchmarks Game spectral-norm Python3 #6, not the worker-based Node entry.
// https://benchmarksgame-team.pages.debian.net/benchmarksgame/program/spectralnorm-python3-6.html
// Authors and BSD-3-Clause license: LICENSE.benchmarksgame.
'use strict';

function eval_A(i, j) {
    const ij = i + j;
    return 1.0 / (ij * (ij + 1) / 2 + i + 1);
}

function eval_A_times_u(u) {
    const result = new Float64Array(u.length);
    for (let i = 0; i < u.length; i += 1) {
        let total = 0;
        for (let j = 0; j < u.length; j += 1) {
            total += eval_A(i, j) * u[j];
        }
        result[i] = total;
    }
    return result;
}

function eval_At_times_u(u) {
    const result = new Float64Array(u.length);
    for (let i = 0; i < u.length; i += 1) {
        let total = 0;
        for (let j = 0; j < u.length; j += 1) {
            total += eval_A(j, i) * u[j];
        }
        result[i] = total;
    }
    return result;
}

function eval_AtA_times_u(u) {
    return eval_At_times_u(eval_A_times_u(u));
}

function spectralnorm(n) {
    let u = new Float64Array(n).fill(1.0);
    let v;
    for (let iteration = 0; iteration < 10; iteration += 1) {
        v = eval_AtA_times_u(u);
        u = eval_AtA_times_u(v);
    }
    let vBv = 0, vv = 0;
    for (let i = 0; i < n; i += 1) {
        vBv += u[i] * v[i];
        vv += v[i] * v[i];
    }
    return Math.sqrt(vBv / vv);
}

const n = process.argv.length > 2 ? Number(process.argv[2]) : 100;
if (!Number.isInteger(n) || n < 1 || n > 10000) {
    console.error('n must be in 1..10000');
    process.exit(1);
}
console.log(spectralnorm(n).toFixed(9));
