#ifndef YY_INTV_H
#define YY_INTV_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Two's-complement integer, 8..256 bits. Unused high bits are zero.
   Arithmetic never wraps and never uses signed C overflow. */
typedef struct IntV {
    uint64_t w[4];
    uint8_t bits;
    uint8_t is_signed;
} IntV;

void intv_zero(IntV *v, int bits, bool is_signed);
bool intv_is_zero(const IntV *v);
bool intv_is_neg(const IntV *v);
int intv_cmp(const IntV *a, const IntV *b);

/* Parse an unsigned digit string (no sign, no underscores) in base 2/10/16.
   Preferred type is i32, or the smallest signed type that fits. 0 on success. */
int intv_parse_pref(IntV *v, const char *digits, int base);

bool intv_convert(IntV *dst, const IntV *src, int bits, bool is_signed);
bool intv_from_u64(IntV *v, uint64_t x, int bits, bool is_signed);
bool intv_from_i64(IntV *v, int64_t x, int bits, bool is_signed);
bool intv_to_i64(const IntV *v, int64_t *out);
bool intv_to_u64(const IntV *v, uint64_t *out);

bool intv_add(IntV *dst, const IntV *a, const IntV *b);
bool intv_sub(IntV *dst, const IntV *a, const IntV *b);
bool intv_mul(IntV *dst, const IntV *a, const IntV *b);
bool intv_div(IntV *dst, const IntV *a, const IntV *b);
bool intv_mod(IntV *dst, const IntV *a, const IntV *b);
bool intv_neg(IntV *dst, const IntV *a);
bool intv_shl(IntV *dst, const IntV *a, const IntV *b);
bool intv_shr(IntV *dst, const IntV *a, const IntV *b);
void intv_and(IntV *dst, const IntV *a, const IntV *b);
void intv_or(IntV *dst, const IntV *a, const IntV *b);
void intv_xor(IntV *dst, const IntV *a, const IntV *b);
void intv_not(IntV *dst, const IntV *a);

int intv_fmt(const IntV *v, char *buf, size_t cap);

bool intv_to_f64_exact(const IntV *v, double *out);
bool intv_to_f32_exact(const IntV *v, float *out);
bool intv_from_f64_trunc(IntV *dst, double f, int bits, bool is_signed);

int intv_selftest(void);

#endif
