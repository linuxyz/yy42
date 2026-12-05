#include "intv.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

static void mask_to(IntV *v) {
    int bits = v->bits;
    if (bits >= 256) {
        return;
    }
    int nfull = bits / 64;
    int rem = bits % 64;
    int start = nfull + (rem ? 1 : 0);
    for (int i = start; i < 4; i++) {
        v->w[i] = 0;
    }
    if (rem) {
        v->w[nfull] &= (1ULL << rem) - 1ULL;
    }
}

void intv_zero(IntV *v, int bits, bool is_signed) {
    memset(v, 0, sizeof *v);
    v->bits = (uint8_t)bits;
    v->is_signed = (uint8_t)is_signed;
}

bool intv_is_zero(const IntV *v) {
    return v->w[0] == 0 && v->w[1] == 0 && v->w[2] == 0 && v->w[3] == 0;
}

static int bit_of4(const uint64_t w[4], int bit) {
    if (bit < 0 || bit >= 256) {
        return 0;
    }
    return (int)((w[bit / 64] >> (bit % 64)) & 1ULL);
}

bool intv_is_neg(const IntV *v) {
    if (!v->is_signed || v->bits == 0) {
        return false;
    }
    return bit_of4(v->w, v->bits - 1) != 0;
}

int intv_cmp(const IntV *a, const IntV *b) {
    int sa = intv_is_neg(a) ? 1 : 0;
    int sb = intv_is_neg(b) ? 1 : 0;
    if (sa != sb) {
        return sa ? -1 : 1;
    }
    for (int i = 3; i >= 0; i--) {
        if (a->w[i] < b->w[i]) {
            return -1;
        }
        if (a->w[i] > b->w[i]) {
            return 1;
        }
    }
    return 0;
}

typedef struct W5 {
    uint64_t w[5];
} W5;

static int w5_bit(const W5 *a, int bit) {
    if (bit < 0 || bit >= 320) {
        return 0;
    }
    return (int)((a->w[bit / 64] >> (bit % 64)) & 1ULL);
}

static void w5_set(W5 *a, int bit) {
    if (bit < 0 || bit >= 320) {
        return;
    }
    a->w[bit / 64] |= 1ULL << (bit % 64);
}

static W5 to_w5(const IntV *v) {
    W5 r;
    memset(&r, 0, sizeof r);
    for (int i = 0; i < 4; i++) {
        r.w[i] = v->w[i];
    }
    if (!intv_is_neg(v)) {
        return r;
    }
    int b = v->bits;
    int limb = b / 64;
    int rem = b % 64;
    if (rem) {
        r.w[limb] |= ~((1ULL << rem) - 1ULL);
        limb++;
    }
    for (int i = limb; i < 5; i++) {
        r.w[i] = UINT64_MAX;
    }
    return r;
}

static W5 w5_u(const IntV *v) {
    W5 r;
    memset(&r, 0, sizeof r);
    for (int i = 0; i < 4; i++) {
        r.w[i] = v->w[i];
    }
    return r;
}

static W5 w5_add(W5 a, W5 b) {
    W5 r;
    uint64_t c = 0;
    for (int i = 0; i < 5; i++) {
        uint64_t s = a.w[i] + b.w[i];
        uint64_t c1 = s < a.w[i] ? 1 : 0;
        uint64_t s2 = s + c;
        uint64_t c2 = s2 < s ? 1 : 0;
        r.w[i] = s2;
        c = c1 + c2;
    }
    return r;
}

static W5 w5_neg(W5 a) {
    W5 n;
    for (int i = 0; i < 5; i++) {
        n.w[i] = ~a.w[i];
    }
    W5 one;
    memset(&one, 0, sizeof one);
    one.w[0] = 1;
    return w5_add(n, one);
}

static bool signed_fits_w5(const W5 *a, int bits) {
    int sign = w5_bit(a, bits - 1);
    for (int b = bits; b < 320; b++) {
        if (w5_bit(a, b) != sign) {
            return false;
        }
    }
    return true;
}

static bool unsigned_fits_w5(const W5 *a, int bits) {
    for (int b = bits; b < 320; b++) {
        if (w5_bit(a, b)) {
            return false;
        }
    }
    return true;
}

static void store_w5(IntV *dst, const W5 *a, int bits, bool is_signed) {
    intv_zero(dst, bits, is_signed);
    for (int i = 0; i < 4; i++) {
        dst->w[i] = a->w[i];
    }
    mask_to(dst);
}

static bool finish_w5(IntV *dst, const W5 *a, int bits, bool is_signed) {
    if (is_signed) {
        if (!signed_fits_w5(a, bits)) {
            return false;
        }
    } else if (!unsigned_fits_w5(a, bits)) {
        return false;
    }
    store_w5(dst, a, bits, is_signed);
    return true;
}

static void mag_of(const IntV *v, uint64_t m[4], bool *neg) {
    memset(m, 0, 32);
    *neg = intv_is_neg(v);
    if (!*neg) {
        memcpy(m, v->w, 32);
        return;
    }
    W5 w = to_w5(v);
    W5 n = w5_neg(w);
    memcpy(m, n.w, 32);
}

static bool mag_is_zero(const uint64_t m[4]) {
    return m[0] == 0 && m[1] == 0 && m[2] == 0 && m[3] == 0;
}

static bool mag_eq_pow2(const uint64_t m[4], int bit) {
    if (bit < 0 || bit >= 256) {
        return false;
    }
    for (int b = 0; b < 256; b++) {
        int on = bit_of4(m, b);
        if (b == bit) {
            if (!on) {
                return false;
            }
        } else if (on) {
            return false;
        }
    }
    return true;
}

static bool mag_ge_pow2(const uint64_t m[4], int bit) {
    if (bit >= 256) {
        return false;
    }
    if (bit < 0) {
        return !mag_is_zero(m);
    }
    for (int b = 255; b >= bit; b--) {
        if (bit_of4(m, b)) {
            return true;
        }
    }
    return false;
}

static bool fits_mag(const uint64_t m[4], bool neg, int bits, bool is_signed) {
    if (!is_signed) {
        if (neg && !mag_is_zero(m)) {
            return false;
        }
        return !mag_ge_pow2(m, bits);
    }
    if (!neg) {
        return !mag_ge_pow2(m, bits - 1);
    }
    if (mag_eq_pow2(m, bits - 1)) {
        return true;
    }
    return !mag_ge_pow2(m, bits - 1);
}

static void set_from_mag(IntV *dst, const uint64_t mag[4], bool neg, int bits, bool is_signed) {
    intv_zero(dst, bits, is_signed);
    if (!neg || mag_is_zero(mag)) {
        memcpy(dst->w, mag, 32);
        mask_to(dst);
        return;
    }
    uint64_t carry = 1;
    for (int i = 0; i < 4; i++) {
        uint64_t inv = ~mag[i];
        uint64_t s = inv + carry;
        carry = s < inv ? 1 : 0;
        dst->w[i] = s;
    }
    mask_to(dst);
}

bool intv_convert(IntV *dst, const IntV *src, int bits, bool is_signed) {
    uint64_t m[4];
    bool neg = false;
    mag_of(src, m, &neg);
    if (!fits_mag(m, neg, bits, is_signed)) {
        return false;
    }
    set_from_mag(dst, m, neg, bits, is_signed);
    return true;
}

bool intv_from_u64(IntV *v, uint64_t x, int bits, bool is_signed) {
    IntV tmp;
    intv_zero(&tmp, 64, false);
    tmp.w[0] = x;
    return intv_convert(v, &tmp, bits, is_signed);
}

bool intv_from_i64(IntV *v, int64_t x, int bits, bool is_signed) {
    IntV tmp;
    intv_zero(&tmp, 64, true);
    uint64_t u = 0;
    memcpy(&u, &x, sizeof u);
    tmp.w[0] = u;
    return intv_convert(v, &tmp, bits, is_signed);
}

bool intv_to_i64(const IntV *v, int64_t *out) {
    IntV tmp;
    if (!intv_convert(&tmp, v, 64, true)) {
        return false;
    }
    uint64_t u = tmp.w[0];
    memcpy(out, &u, sizeof *out);
    return true;
}

bool intv_to_u64(const IntV *v, uint64_t *out) {
    IntV tmp;
    if (!intv_convert(&tmp, v, 64, false)) {
        return false;
    }
    *out = tmp.w[0];
    return true;
}

static bool bin_w5(IntV *dst, const IntV *a, const IntV *b, int which) {
    int bits = a->bits;
    bool sg = a->is_signed;
    W5 wa = sg ? to_w5(a) : w5_u(a);
    W5 wb = sg ? to_w5(b) : w5_u(b);
    W5 r;
    if (which == 0) {
        r = w5_add(wa, wb);
    } else {
        r = w5_add(wa, w5_neg(wb));
    }
    return finish_w5(dst, &r, bits, sg);
}

bool intv_add(IntV *dst, const IntV *a, const IntV *b) {
    return bin_w5(dst, a, b, 0);
}

bool intv_sub(IntV *dst, const IntV *a, const IntV *b) {
    return bin_w5(dst, a, b, 1);
}

bool intv_neg(IntV *dst, const IntV *a) {
    W5 wa = a->is_signed ? to_w5(a) : w5_u(a);
    W5 r = w5_neg(wa);
    return finish_w5(dst, &r, a->bits, a->is_signed);
}

static void mul_u64(uint64_t a, uint64_t b, uint64_t *hi, uint64_t *lo) {
    uint64_t a0 = (uint32_t)a;
    uint64_t a1 = a >> 32;
    uint64_t b0 = (uint32_t)b;
    uint64_t b1 = b >> 32;
    uint64_t p0 = a0 * b0;
    uint64_t p1 = a0 * b1;
    uint64_t p2 = a1 * b0;
    uint64_t p3 = a1 * b1;
    uint64_t mid = (p0 >> 32) + (uint32_t)p1 + (uint32_t)p2;
    *lo = (mid << 32) | (uint32_t)p0;
    *hi = p3 + (p1 >> 32) + (p2 >> 32) + (mid >> 32);
}

static void mul4(const uint64_t a[4], const uint64_t b[4], uint64_t p[8]) {
    memset(p, 0, 64);
    for (int i = 0; i < 4; i++) {
        uint64_t carry = 0;
        for (int j = 0; j < 4; j++) {
            uint64_t hi = 0;
            uint64_t lo = 0;
            mul_u64(a[i], b[j], &hi, &lo);
            uint64_t s1 = p[i + j] + lo;
            uint64_t c1 = s1 < p[i + j] ? 1 : 0;
            uint64_t s2 = s1 + carry;
            uint64_t c2 = s2 < s1 ? 1 : 0;
            p[i + j] = s2;
            uint64_t nc = hi + c1;
            uint64_t c3 = nc < hi ? 1 : 0;
            uint64_t nc2 = nc + c2;
            c3 += nc2 < c2 ? 1 : 0;
            carry = nc2;
            if (c3) {
                /* Product of two 256-bit values fits in 512 bits, so a
                   carry out of this limb is folded into the next add. */
                uint64_t t = p[i + j + 1] + c3;
                uint64_t tc = t < p[i + j + 1] ? 1 : 0;
                p[i + j + 1] = t;
                if (tc && i + j + 2 < 8) {
                    p[i + j + 2] += 1;
                }
            }
        }
        uint64_t t = p[i + 4] + carry;
        uint64_t tc = t < p[i + 4] ? 1 : 0;
        p[i + 4] = t;
        if (tc && i + 5 < 8) {
            p[i + 5] += 1;
        }
    }
}

static int bit_of8(const uint64_t w[8], int bit) {
    if (bit < 0 || bit >= 512) {
        return 0;
    }
    return (int)((w[bit / 64] >> (bit % 64)) & 1ULL);
}

static bool mag8_ge_pow2(const uint64_t m[8], int bit) {
    if (bit >= 512) {
        return false;
    }
    for (int b = 511; b >= bit; b--) {
        if (bit_of8(m, b)) {
            return true;
        }
    }
    return false;
}

static bool mag8_eq_pow2(const uint64_t m[8], int bit) {
    if (bit < 0 || bit >= 512) {
        return false;
    }
    for (int b = 0; b < 512; b++) {
        int on = bit_of8(m, b);
        if (b == bit) {
            if (!on) {
                return false;
            }
        } else if (on) {
            return false;
        }
    }
    return true;
}

bool intv_mul(IntV *dst, const IntV *a, const IntV *b) {
    uint64_t ma[4], mb[4], p[8];
    bool na = false, nb = false;
    mag_of(a, ma, &na);
    mag_of(b, mb, &nb);
    mul4(ma, mb, p);
    bool neg = na ^ nb;
    int bits = a->bits;
    bool sg = a->is_signed;
    if (!sg) {
        if (neg && !(p[0] == 0 && p[1] == 0 && p[2] == 0 && p[3] == 0 && p[4] == 0 && p[5] == 0 &&
                     p[6] == 0 && p[7] == 0)) {
            return false;
        }
        if (mag8_ge_pow2(p, bits)) {
            return false;
        }
    } else if (!neg) {
        if (mag8_ge_pow2(p, bits - 1)) {
            return false;
        }
    } else {
        if (!(mag8_eq_pow2(p, bits - 1) || !mag8_ge_pow2(p, bits - 1))) {
            return false;
        }
        if (mag8_ge_pow2(p, bits)) {
            return false;
        }
    }
    uint64_t low[4];
    memcpy(low, p, 32);
    set_from_mag(dst, low, neg && sg, bits, sg);
    return true;
}

static int cmp5(const uint64_t a[5], const uint64_t b[5]) {
    for (int i = 4; i >= 0; i--) {
        if (a[i] < b[i]) {
            return -1;
        }
        if (a[i] > b[i]) {
            return 1;
        }
    }
    return 0;
}

static void sub5(uint64_t a[5], const uint64_t b[5]) {
    uint64_t br = 0;
    for (int i = 0; i < 5; i++) {
        uint64_t ai = a[i];
        uint64_t d = ai - b[i];
        uint64_t b1 = d > ai ? 1 : 0;
        uint64_t d2 = d - br;
        uint64_t b2 = d2 > d ? 1 : 0;
        a[i] = d2;
        br = b1 + b2;
    }
}

static int bitlen4(const uint64_t a[4]) {
    for (int i = 3; i >= 0; i--) {
        if (a[i]) {
            for (int b = 63; b >= 0; b--) {
                if ((a[i] >> b) & 1ULL) {
                    return i * 64 + b + 1;
                }
            }
        }
    }
    return 0;
}

static void div4(const uint64_t n[4], const uint64_t d[4], uint64_t q[4], uint64_t r[4]) {
    uint64_t rr[5];
    uint64_t dd[5];
    memset(rr, 0, sizeof rr);
    memset(dd, 0, sizeof dd);
    memset(q, 0, 32);
    memcpy(dd, d, 32);
    int nb = bitlen4(n);
    for (int i = nb - 1; i >= 0; i--) {
        uint64_t c = 0;
        for (int k = 0; k < 5; k++) {
            uint64_t nc = rr[k] >> 63;
            rr[k] = (rr[k] << 1) | c;
            c = nc;
        }
        if ((n[i / 64] >> (i % 64)) & 1ULL) {
            rr[0] |= 1ULL;
        }
        if (cmp5(rr, dd) >= 0) {
            sub5(rr, dd);
            q[i / 64] |= 1ULL << (i % 64);
        }
    }
    memcpy(r, rr, 32);
}

bool intv_div(IntV *dst, const IntV *a, const IntV *b) {
    uint64_t ma[4], mb[4], q[4], r[4];
    bool na = false, nb = false;
    mag_of(a, ma, &na);
    mag_of(b, mb, &nb);
    if (mag_is_zero(mb)) {
        return false;
    }
    div4(ma, mb, q, r);
    bool neg = a->is_signed && (na ^ nb);
    if (!fits_mag(q, neg, a->bits, a->is_signed)) {
        return false;
    }
    set_from_mag(dst, q, neg, a->bits, a->is_signed);
    return true;
}

bool intv_mod(IntV *dst, const IntV *a, const IntV *b) {
    uint64_t ma[4], mb[4], q[4], r[4];
    bool na = false, nb = false;
    mag_of(a, ma, &na);
    mag_of(b, mb, &nb);
    (void)nb;
    if (mag_is_zero(mb)) {
        return false;
    }
    div4(ma, mb, q, r);
    bool neg = a->is_signed && na && !mag_is_zero(r);
    if (!fits_mag(r, neg, a->bits, a->is_signed)) {
        return false;
    }
    set_from_mag(dst, r, neg, a->bits, a->is_signed);
    return true;
}

static bool shift_amount(const IntV *b, int width, uint32_t *out) {
    if (intv_is_neg(b)) {
        return false;
    }
    uint64_t u = 0;
    if (!intv_to_u64(b, &u)) {
        return false;
    }
    if (u >= (uint64_t)width) {
        return false;
    }
    *out = (uint32_t)u;
    return true;
}

bool intv_shl(IntV *dst, const IntV *a, const IntV *b) {
    uint32_t sh = 0;
    if (!shift_amount(b, a->bits, &sh)) {
        return false;
    }
    if (a->is_signed && intv_is_neg(a)) {
        return false;
    }
    uint64_t m[4];
    bool neg = false;
    mag_of(a, m, &neg);
    int allow = a->is_signed ? a->bits - 1 : a->bits;
    for (int bit = 0; bit < 256; bit++) {
        if (bit_of4(m, bit) && bit + (int)sh >= allow) {
            return false;
        }
    }
    uint64_t o[4];
    memset(o, 0, sizeof o);
    for (int bit = 0; bit < 256; bit++) {
        if (bit_of4(m, bit)) {
            int nb = bit + (int)sh;
            if (nb < 256) {
                o[nb / 64] |= 1ULL << (nb % 64);
            }
        }
    }
    set_from_mag(dst, o, false, a->bits, a->is_signed);
    return true;
}

static W5 w5_shr_logical(W5 a, uint32_t sh) {
    W5 r;
    memset(&r, 0, sizeof r);
    if (sh >= 320) {
        if (w5_bit(&a, 319)) {
            for (int i = 0; i < 5; i++) {
                r.w[i] = UINT64_MAX;
            }
        }
        return r;
    }
    for (int b = 0; b + (int)sh < 320; b++) {
        if (w5_bit(&a, b + (int)sh)) {
            w5_set(&r, b);
        }
    }
    /* Sign-extended inputs keep the sign in the vacated high bits. */
    if (sh > 0 && w5_bit(&a, 319)) {
        for (int b = 320 - (int)sh; b < 320; b++) {
            w5_set(&r, b);
        }
    }
    return r;
}

bool intv_shr(IntV *dst, const IntV *a, const IntV *b) {
    uint32_t sh = 0;
    if (!shift_amount(b, a->bits, &sh)) {
        return false;
    }
    W5 wa = a->is_signed ? to_w5(a) : w5_u(a);
    W5 r = w5_shr_logical(wa, sh);
    return finish_w5(dst, &r, a->bits, a->is_signed);
}

void intv_and(IntV *dst, const IntV *a, const IntV *b) {
    intv_zero(dst, a->bits, a->is_signed);
    for (int i = 0; i < 4; i++) {
        dst->w[i] = a->w[i] & b->w[i];
    }
    mask_to(dst);
}

void intv_or(IntV *dst, const IntV *a, const IntV *b) {
    intv_zero(dst, a->bits, a->is_signed);
    for (int i = 0; i < 4; i++) {
        dst->w[i] = a->w[i] | b->w[i];
    }
    mask_to(dst);
}

void intv_xor(IntV *dst, const IntV *a, const IntV *b) {
    intv_zero(dst, a->bits, a->is_signed);
    for (int i = 0; i < 4; i++) {
        dst->w[i] = a->w[i] ^ b->w[i];
    }
    mask_to(dst);
}

void intv_not(IntV *dst, const IntV *a) {
    intv_zero(dst, a->bits, a->is_signed);
    for (int i = 0; i < 4; i++) {
        dst->w[i] = ~a->w[i];
    }
    mask_to(dst);
}

static uint32_t divmod10_4(uint64_t m[4]) {
    uint32_t h[8];
    for (int i = 0; i < 4; i++) {
        h[i * 2] = (uint32_t)m[i];
        h[i * 2 + 1] = (uint32_t)(m[i] >> 32);
    }
    uint32_t rem = 0;
    for (int i = 7; i >= 0; i--) {
        uint64_t cur = ((uint64_t)rem << 32) | h[i];
        h[i] = (uint32_t)(cur / 10ULL);
        rem = (uint32_t)(cur % 10ULL);
    }
    for (int i = 0; i < 4; i++) {
        m[i] = (uint64_t)h[i * 2] | ((uint64_t)h[i * 2 + 1] << 32);
    }
    return rem;
}

int intv_fmt(const IntV *v, char *buf, size_t cap) {
    uint64_t m[4];
    bool neg = false;
    mag_of(v, m, &neg);
    char tmp[128];
    int n = 0;
    if (mag_is_zero(m)) {
        tmp[n++] = '0';
    } else {
        while (!mag_is_zero(m)) {
            uint32_t d = divmod10_4(m);
            tmp[n++] = (char)('0' + d);
        }
    }
    size_t need = (size_t)n + (neg ? 1 : 0);
    if (cap < need + 1) {
        return -1;
    }
    size_t i = 0;
    if (neg) {
        buf[i++] = '-';
    }
    while (n > 0) {
        buf[i++] = tmp[--n];
    }
    buf[i] = 0;
    return (int)i;
}

static bool mag_mul_add_small(uint64_t m[4], uint32_t k, uint32_t add) {
    uint64_t carry = add;
    for (int i = 0; i < 4; i++) {
        uint64_t hi = 0, lo = 0;
        mul_u64(m[i], k, &hi, &lo);
        uint64_t s = lo + carry;
        uint64_t c = s < lo ? 1 : 0;
        m[i] = s;
        uint64_t nc = hi + c;
        if (nc < hi) {
            return false;
        }
        carry = nc;
    }
    return carry == 0;
}

int intv_parse_pref(IntV *v, const char *digits, int base) {
    uint64_t m[4];
    memset(m, 0, sizeof m);
    if (!digits || !digits[0]) {
        return -1;
    }
    for (const char *p = digits; *p; p++) {
        int d;
        char c = *p;
        if (c >= '0' && c <= '9') {
            d = c - '0';
        } else if (c >= 'a' && c <= 'f') {
            d = c - 'a' + 10;
        } else if (c >= 'A' && c <= 'F') {
            d = c - 'A' + 10;
        } else {
            return -1;
        }
        if (d >= base) {
            return -1;
        }
        if (!mag_mul_add_small(m, (uint32_t)base, (uint32_t)d)) {
            return -1;
        }
    }
    int bits = 0;
    if (!mag_ge_pow2(m, 31)) {
        bits = 32;
    } else if (!mag_ge_pow2(m, 63)) {
        bits = 64;
    } else if (!mag_ge_pow2(m, 127)) {
        bits = 128;
    } else if (!mag_ge_pow2(m, 255)) {
        bits = 256;
    } else {
        return -1;
    }
    set_from_mag(v, m, false, bits, true);
    return 0;
}

static int mag_top(const uint64_t m[4]) {
    return bitlen4(m);
}

bool intv_to_f64_exact(const IntV *v, double *out) {
    uint64_t m[4];
    bool neg = false;
    mag_of(v, m, &neg);
    if (mag_is_zero(m)) {
        *out = 0.0;
        return true;
    }
    int L = mag_top(m);
    if (L > 1024) {
        return false;
    }
    uint64_t sig = 0;
    int sh = 0;
    if (L <= 53) {
        sig = m[0];
        sh = 0;
    } else {
        sh = L - 53;
        for (int b = 0; b < sh; b++) {
            if (bit_of4(m, b)) {
                return false;
            }
        }
        for (int b = 0; b < 53; b++) {
            if (bit_of4(m, sh + b)) {
                sig |= 1ULL << b;
            }
        }
    }
    double r = ldexp((double)sig, sh);
    if (!isfinite(r)) {
        return false;
    }
    if (neg) {
        r = -r;
    }
    if (r == 0.0) {
        r = 0.0;
    }
    *out = r;
    return true;
}

bool intv_to_f32_exact(const IntV *v, float *out) {
    uint64_t m[4];
    bool neg = false;
    mag_of(v, m, &neg);
    if (mag_is_zero(m)) {
        *out = 0.0f;
        return true;
    }
    int L = mag_top(m);
    if (L > 128) {
        return false;
    }
    uint64_t sig = 0;
    int sh = 0;
    if (L <= 24) {
        sig = m[0];
        sh = 0;
    } else {
        sh = L - 24;
        for (int b = 0; b < sh; b++) {
            if (bit_of4(m, b)) {
                return false;
            }
        }
        for (int b = 0; b < 24; b++) {
            if (bit_of4(m, sh + b)) {
                sig |= 1ULL << b;
            }
        }
    }
    float r = ldexpf((float)sig, sh);
    if (!isfinite(r)) {
        return false;
    }
    if (neg) {
        r = -r;
    }
    if (r == 0.0f) {
        r = 0.0f;
    }
    *out = r;
    return true;
}

bool intv_from_f64_trunc(IntV *dst, double f, int bits, bool is_signed) {
    if (!isfinite(f)) {
        return false;
    }
    if (f == 0.0) {
        intv_zero(dst, bits, is_signed);
        return true;
    }
    int neg = f < 0.0;
    double af = fabs(f);
    int exp = 0;
    double frac = frexp(af, &exp);
    if (exp <= 0) {
        intv_zero(dst, bits, is_signed);
        return true;
    }
    double scaled = ldexp(frac, 53);
    if (!(scaled >= 0.0) || scaled >= 18446744073709551616.0) {
        return false;
    }
    uint64_t sig = (uint64_t)scaled;
    int sh = exp - 53;
    uint64_t mag[4];
    memset(mag, 0, sizeof mag);
    if (sh >= 0) {
        if (sh >= 256) {
            return false;
        }
        int limb = sh / 64;
        int rem = sh % 64;
        if (limb < 4) {
            mag[limb] |= sig << rem;
        }
        if (rem && limb + 1 < 4) {
            mag[limb + 1] |= sig >> (64 - rem);
        } else if (rem && (sig >> (64 - rem)) != 0) {
            return false;
        }
        if (limb >= 4) {
            return false;
        }
    } else {
        int rsh = -sh;
        if (rsh >= 64) {
            sig = 0;
        } else {
            sig >>= rsh;
        }
        mag[0] = sig;
    }
    if (!fits_mag(mag, neg, bits, is_signed)) {
        return false;
    }
    set_from_mag(dst, mag, neg, bits, is_signed);
    return true;
}

static int g_fail;

static void expect_true(int cond, const char *msg) {
    if (!cond) {
        fprintf(stderr, "intv selftest: %s\n", msg);
        g_fail++;
    }
}

static IntV must_i(int64_t x, int bits, bool sg) {
    IntV v;
    memset(&v, 0, sizeof v);
    int ok = sg ? intv_from_i64(&v, x, bits, true) : intv_from_u64(&v, (uint64_t)x, bits, false);
    expect_true(ok, "from");
    return v;
}

int intv_selftest(void) {
    g_fail = 0;
    IntV a, b, c, p;
    expect_true(intv_parse_pref(&p, "0", 10) == 0 && p.bits == 32 && p.is_signed, "pref0");
    expect_true(intv_parse_pref(&p, "2147483647", 10) == 0 && p.bits == 32, "pref i32 max");
    expect_true(intv_parse_pref(&p, "2147483648", 10) == 0 && p.bits == 64, "pref i64");
    expect_true(intv_parse_pref(&p, "FF", 16) == 0 && p.bits == 32, "hex");
    char buf[128];
    a = must_i(-5, 32, true);
    b = must_i(2, 32, true);
    expect_true(intv_div(&c, &a, &b), "div");
    expect_true(intv_fmt(&c, buf, sizeof buf) > 0 && strcmp(buf, "-2") == 0, "div fmt");
    expect_true(intv_mod(&c, &a, &b), "mod");
    expect_true(intv_fmt(&c, buf, sizeof buf) > 0 && strcmp(buf, "-1") == 0, "mod fmt");
    a = must_i(5, 32, true);
    b = must_i(-2, 32, true);
    expect_true(intv_div(&c, &a, &b) && intv_fmt(&c, buf, sizeof buf) > 0 && strcmp(buf, "-2") == 0, "div signs");
    expect_true(intv_mod(&c, &a, &b) && intv_fmt(&c, buf, sizeof buf) > 0 && strcmp(buf, "1") == 0, "mod signs");

    a = must_i((int64_t)(-2147483647 - 1), 32, true);
    b = must_i(-1, 32, true);
    expect_true(!intv_div(&c, &a, &b), "min/-1");
    {
        IntV one = must_i(1, 32, true);
        expect_true(intv_div(&c, &a, &one) && intv_cmp(&c, &a) == 0, "min/1");
    }
    b = must_i(0, 32, true);
    expect_true(!intv_div(&c, &a, &b) && !intv_mod(&c, &a, &b), "div0");

    a = must_i(127, 8, true);
    b = must_i(1, 8, true);
    expect_true(!intv_add(&c, &a, &b), "i8 overflow");
    a = must_i(200, 8, false);
    b = must_i(100, 8, false);
    expect_true(!intv_add(&c, &a, &b), "u8 overflow");
    {
        IntV u200 = must_i(200, 8, false);
        IntV u50 = must_i(50, 8, false);
        IntV u1 = must_i(1, 8, false);
        IntV u2 = must_i(2, 8, false);
        expect_true(intv_add(&c, &u200, &u50), "u8 ok");
        expect_true(intv_fmt(&c, buf, sizeof buf) > 0 && strcmp(buf, "250") == 0, "250");
        expect_true(!intv_sub(&c, &u1, &u2), "u8 sub");
    }

    a = must_i(0, 32, true);
    intv_not(&c, &a);
    {
        IntV neg1 = must_i(-1, 32, true);
        expect_true(intv_cmp(&c, &neg1) == 0, "not");
    }

    a = must_i(1, 32, true);
    b = must_i(31, 32, true);
    expect_true(!intv_shl(&c, &a, &b), "shl overflow");
    b = must_i(2, 32, true);
    {
        IntV four = must_i(4, 32, true);
        expect_true(intv_shl(&c, &a, &b) && intv_cmp(&c, &four) == 0, "shl");
    }
    a = must_i(-8, 32, true);
    b = must_i(1, 32, true);
    {
        IntV m4 = must_i(-4, 32, true);
        expect_true(intv_shr(&c, &a, &b) && intv_cmp(&c, &m4) == 0, "ashr");
    }
    expect_true(!intv_shl(&c, &a, &b), "shl neg");
    a = must_i(1, 32, false);
    /* u32 1 stored as unsigned 1 */
    {
        IntV u, sh, r;
        expect_true(intv_from_u64(&u, 0x80000000ULL, 32, false), "u32 hi");
        expect_true(intv_from_u64(&sh, 1, 32, false), "sh1");
        expect_true(intv_shr(&r, &u, &sh), "lshr");
        uint64_t uu = 0;
        expect_true(intv_to_u64(&r, &uu) && uu == 0x40000000ULL, "lshr val");
    }

    a = must_i(-5, 32, true);
    b = must_i(-5, 32, true);
    {
        IntV twenty = must_i(25, 32, true);
        expect_true(intv_mul(&c, &a, &b) && intv_cmp(&c, &twenty) == 0, "mul");
    }
    a = must_i((int64_t)(-2147483647 - 1), 32, true);
    {
        IntV neg1 = must_i(-1, 32, true);
        IntV one = must_i(1, 32, true);
        expect_true(!intv_mul(&c, &a, &neg1), "mul min");
        expect_true(!intv_neg(&c, &a), "neg min");
        expect_true(intv_neg(&c, &neg1) && intv_cmp(&c, &one) == 0, "neg -1");
    }

    double d = 0;
    expect_true(intv_parse_pref(&p, "9007199254740992", 10) == 0, "2^53 parse");
    expect_true(intv_to_f64_exact(&p, &d) && d == 9007199254740992.0, "2^53 exact");
    expect_true(intv_parse_pref(&p, "9007199254740993", 10) == 0, "2^53+1");
    expect_true(!intv_to_f64_exact(&p, &d), "2^53+1 inexact");
    {
        IntV one = must_i(1, 32, true);
        IntV neg1 = must_i(-1, 32, true);
        IntV i127 = must_i(127, 8, true);
        expect_true(intv_from_f64_trunc(&c, 1.9, 32, true) && intv_cmp(&c, &one) == 0, "trunc 1.9");
        expect_true(intv_from_f64_trunc(&c, -1.9, 32, true) && intv_cmp(&c, &neg1) == 0, "trunc -1.9");
        expect_true(intv_from_f64_trunc(&c, 127.9, 8, true) && intv_cmp(&c, &i127) == 0, "trunc i8");
    }
    expect_true(!intv_from_f64_trunc(&c, 128.0, 8, true), "trunc i8 overflow");
    expect_true(!intv_from_f64_trunc(&c, 1e20, 32, true), "trunc big");

    /* 2^200 + 2^200 = 2^201 */
    {
        uint64_t m[4];
        memset(m, 0, sizeof m);
        m[200 / 64] = 1ULL << (200 % 64);
        IntV x, y, s;
        set_from_mag(&x, m, false, 256, true);
        set_from_mag(&y, m, false, 256, true);
        expect_true(intv_add(&s, &x, &y), "i256 add");
        uint64_t em[4];
        memset(em, 0, sizeof em);
        em[201 / 64] = 1ULL << (201 % 64);
        IntV e;
        set_from_mag(&e, em, false, 256, true);
        expect_true(intv_cmp(&s, &e) == 0, "2^201");
        IntV two = must_i(2, 256, true);
        expect_true(intv_mul(&s, &x, &two) && intv_cmp(&s, &e) == 0, "i256 mul2");
    }

#if defined(__SIZEOF_INT128__)
    {
        uint64_t seed = 0x123456789abcdefULL;
        for (int n = 0; n < 200; n++) {
            seed = seed * 6364136223846793005ULL + 1;
            int64_t xa = (int64_t)seed;
            seed = seed * 6364136223846793005ULL + 1;
            int64_t xb = (int64_t)(seed >> 7);
            if (xb == 0) {
                xb = 1;
            }
            IntV ia = must_i(xa, 64, true);
            IntV ib = must_i(xb, 64, true);
            __int128 A = xa;
            __int128 B = xb;
            IntV r;
            __int128 sum = A + B;
            bool ok = sum <= (__int128)INT64_MAX && sum >= (__int128)INT64_MIN;
            bool got = intv_add(&r, &ia, &ib);
            expect_true(got == ok, "i64 add range");
            if (ok) {
                int64_t rv = 0;
                expect_true(intv_to_i64(&r, &rv) && rv == (int64_t)sum, "i64 add val");
            }
            if (B != 0) {
                __int128 q = A / B;
                __int128 m = A % B;
                /* gcc __int128 division truncates toward 0 */
                bool qd = intv_div(&r, &ia, &ib);
                bool qok = q <= (__int128)INT64_MAX && q >= (__int128)INT64_MIN;
                expect_true(qd == qok, "i64 div range");
                if (qok && qd) {
                    int64_t rv = 0;
                    expect_true(intv_to_i64(&r, &rv) && rv == (int64_t)q, "i64 div val");
                }
                bool md = intv_mod(&r, &ia, &ib);
                expect_true(md, "i64 mod");
                if (md) {
                    int64_t rv = 0;
                    expect_true(intv_to_i64(&r, &rv) && rv == (int64_t)m, "i64 mod val");
                }
            }
        }
    }
#endif
    if (g_fail) {
        fprintf(stderr, "intv selftest failures: %d\n", g_fail);
        return 1;
    }
    return 0;
}
