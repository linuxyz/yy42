#include "internal.h"
#include <math.h>
static Y1Status finite_result(Y1Context *ctx, double value, double *out) {
    if (!isfinite(value)) return y1_rt_error(ctx, Y1_ERROR_RANGE, "non-finite numeric result");
    *out = value == 0 ? 0 : value;
    return Y1_OK;
}
#define Y1_MATH_UNARY(name, domain, message) \
Y1Status y1_math_##name(Y1Context *ctx, double a, double *out) { \
    if (!isfinite(a)) return y1_rt_error(ctx, Y1_ERROR_RANGE, "non-finite numeric argument"); \
    if (!(domain)) return y1_rt_error(ctx, Y1_ERROR_RANGE, message); \
    return finite_result(ctx, name(a), out); \
}
#include "y1_math.def"
#undef Y1_MATH_UNARY
Y1Status y1_math_atan2(Y1Context *ctx, double a, double b, double *out) {
    if (!isfinite(a) || !isfinite(b)) return y1_rt_error(ctx, Y1_ERROR_RANGE, "non-finite numeric argument");
    return finite_result(ctx, atan2(a, b), out);
}
void y1_srand(Y1Context *ctx, uint64_t seed) { ctx->random_state = seed; }
Y1Status y1_rand(Y1Context *ctx, double upper, double *out) {
    if (upper <= 0 || !isfinite(upper)) return y1_rt_error(ctx, Y1_ERROR_RANGE, "rand bound must be positive");
    ctx->random_state += UINT64_C(0x9e3779b97f4a7c15);
    uint64_t z = ctx->random_state;
    z = (z ^ (z >> 30)) * UINT64_C(0xbf58476d1ce4e5b9);
    z = (z ^ (z >> 27)) * UINT64_C(0x94d049bb133111eb);
    z ^= z >> 31;
    return finite_result(ctx, (double)(z >> 11) * 0x1p-53 * upper, out);
}
