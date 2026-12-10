#include "internal.h"
typedef struct { Y1Context *ctx; Y1Status status; } IntOperation;
#include <string.h>
#include <math.h>

Y1Int y1_int(int64_t n) {
    Y1Int v = {0};
    v.negative = n < 0;
    uint64_t u = n < 0 ? (uint64_t)(-(n + 1)) + 1 : (uint64_t)n;
    v.words[0] = (uint32_t)u;
    v.words[1] = (uint32_t)(u >> 32);
    return v;
}
bool y1_int_zero(Y1Int a) {
    for (int i = 0; i < 16; ++i)
        if (a.words[i])
            return false;
    return true;
}
static int magnitude(Y1Int a, Y1Int b) {
    for (int i = 15; i >= 0; --i)
        if (a.words[i] != b.words[i])
            return a.words[i] < b.words[i] ? -1 : 1;
    return 0;
}
int y1_int_compare(Y1Int a, Y1Int b) {
    if (y1_int_zero(a))
        a.negative = false;
    if (y1_int_zero(b))
        b.negative = false;
    if (a.negative != b.negative)
        return a.negative ? -1 : 1;
    return magnitude(a, b) * (a.negative ? -1 : 1);
}
static int bits(Y1Int a) {
    for (int i = 15; i >= 0; --i)
        if (a.words[i]) {
            uint32_t n = a.words[i];
            int b = 0;
            while (n) {
                ++b;
                n >>= 1;
            }
            return i * 32 + b;
        }
    return 0;
}
bool y1_int_fits(Y1Int a, int width, bool sign) {
    if (width < 1 || width > 512) return false;
    int n = bits(a);
    if (!n)
        return true;
    if (a.negative) {
        if (!sign || n > width)
            return false;
        if (n < width)
            return true;
        for (int i = 0; i < 16; ++i) {
            uint32_t expected = i == (width - 1) / 32 ? UINT32_C(1) << ((width - 1) % 32) : 0;
            if (a.words[i] != expected)
                return false;
        }
        return true;
    }
    return n <= width - (sign ? 1 : 0);
}
static Y1Int add_mag(IntOperation *y, Y1Int a, Y1Int b) {
    Y1Int r = {0};
    uint64_t carry = 0;
    for (int i = 0; i < 16; ++i) {
        carry += (uint64_t)a.words[i] + b.words[i];
        r.words[i] = (uint32_t)carry;
        carry >>= 32;
    }
    if (carry)
        { y->status = y1_rt_error(y->ctx,Y1_ERROR_RANGE,"integer intermediate overflow"); return (Y1Int){0}; }
    return r;
}
static Y1Int sub_mag(Y1Int a, Y1Int b) {
    Y1Int r = {0};
    uint64_t borrow = 0;
    for (int i = 0; i < 16; ++i) {
        uint64_t x = a.words[i], n = (uint64_t)b.words[i] + borrow;
        r.words[i] = (uint32_t)(x - n);
        borrow = x < n;
    }
    return r;
}
static Y1Int add(IntOperation *y, Y1Int a, Y1Int b) {
    Y1Int r;
    if (a.negative == b.negative) {
        r = add_mag(y, a, b);
        r.negative = a.negative;
    } else if (magnitude(a, b) >= 0) {
        r = sub_mag(a, b);
        r.negative = a.negative;
    } else {
        r = sub_mag(b, a);
        r.negative = b.negative;
    }
    if (y1_int_zero(r))
        r.negative = false;
    return r;
}
static Y1Int shift(IntOperation *y, Y1Int a, int n) {
    if (n < 0 || n > 511)
        { y->status = y1_rt_error(y->ctx,Y1_ERROR_RANGE,"invalid shift count"); return (Y1Int){0}; }
    if (bits(a) + n > 512)
        { y->status = y1_rt_error(y->ctx,Y1_ERROR_RANGE,"integer intermediate overflow"); return (Y1Int){0}; }
    Y1Int r = {0};
    r.negative = a.negative;
    for (int i = 0; i < 512 - n; ++i)
        if ((a.words[i / 32] >> (i % 32)) & 1)
            r.words[(i + n) / 32] |= UINT32_C(1) << ((i + n) % 32);
    return r;
}
static Y1Int right(Y1Int a, int n) {
    Y1Int r = {0};
    r.negative = a.negative;
    for (int i = n; i < 512; ++i)
        if ((a.words[i / 32] >> (i % 32)) & 1)
            r.words[(i - n) / 32] |= UINT32_C(1) << ((i - n) % 32);
    if (y1_int_zero(r))
        r.negative = false;
    return r;
}
static void divmod(IntOperation *y, Y1Int a, Y1Int b, Y1Int *q, Y1Int *r) {
    if (y1_int_zero(b)) {
        *q = *r = (Y1Int){0};
        y->status = y1_rt_error(y->ctx,Y1_ERROR_RANGE,"division by zero"); return;
    }
    bool an = a.negative, bn = b.negative;
    a.negative = b.negative = false;
    *q = y1_int(0);
    *r = y1_int(0);
    for (int i = bits(a) - 1; i >= 0; --i) {
        *r = shift(y, *r, 1);
        r->words[0] |= (a.words[i / 32] >> (i % 32)) & 1;
        if (magnitude(*r, b) >= 0) {
            *r = sub_mag(*r, b);
            q->words[i / 32] |= UINT32_C(1) << (i % 32);
        }
    }
    q->negative = (an != bn) && !y1_int_zero(*q);
    r->negative = an && !y1_int_zero(*r);
}
static Y1Int rt_int_op(IntOperation *y, const char *op, Y1Int a, Y1Int b) {
    if (!strcmp(op, "+"))
        return add(y, a, b);
    if (!strcmp(op, "-")) {
        if (!y1_int_zero(b))
            b.negative = !b.negative;
        return add(y, a, b);
    }
    if (!strcmp(op, "*")) {
        Y1Int r = {0};
        for (int j = 0; j < bits(b); ++j)
            if ((b.words[j / 32] >> (j % 32)) & 1)
                r = add_mag(y, r, shift(y, a, j));
        r.negative = (a.negative != b.negative) && !y1_int_zero(r);
        return r;
    }
    if (!strcmp(op, "/") || !strcmp(op, "%")) {
        Y1Int q, r;
        divmod(y, a, b, &q, &r);
        return op[0] == '/' ? q : r;
    }
    if (!strcmp(op, "<<") || !strcmp(op, ">>")) {
        if (b.negative || bits(b) > 9)
            { y->status = y1_rt_error(y->ctx,Y1_ERROR_RANGE,"invalid shift count"); return (Y1Int){0}; }
        int n = (int)b.words[0];
        if (op[0] == '<')
            return shift(y, a, n);
        if (a.negative) {
            Y1Int mask = y1_int(1);
            mask = shift(y, mask, n);
            mask = sub_mag(mask, y1_int(1));
            Y1Int magnitude_a = a;
            magnitude_a.negative = false;
            Y1Int adjusted = add_mag(y, magnitude_a, mask);
            adjusted = right(adjusted, n);
            adjusted.negative = !y1_int_zero(adjusted);
            return adjusted;
        }
        return right(a, n);
    }
    Y1Int x = a, z = b, r = {0};
    if (a.negative) {
        for (int i = 0; i < 16; ++i)
            x.words[i] = ~a.words[i];
        x.negative = false;
        x = add_mag(y, x, y1_int(1));
    }
    if (b.negative) {
        for (int i = 0; i < 16; ++i)
            z.words[i] = ~b.words[i];
        z.negative = false;
        z = add_mag(y, z, y1_int(1));
    }
    for (int i = 0; i < 16; ++i)
        r.words[i] = !strcmp(op, "&")   ? x.words[i] & z.words[i]
                     : !strcmp(op, "|") ? x.words[i] | z.words[i]
                                        : x.words[i] ^ z.words[i];
    if (r.words[15] & UINT32_C(0x80000000)) {
        for (int i = 0; i < 16; ++i)
            r.words[i] = ~r.words[i];
        r = add_mag(y, r, y1_int(1));
        r.negative = true;
    }
    return r;
}
static Y1Int rt_int_parse(IntOperation *y, Y1String s) {
    Y1Int r = {0};
    size_t at = 0;
    int base = 10;
    if (s.size > 2 && s.data[0] == '0') {
        if (s.data[1] == 'x' || s.data[1] == 'X') {
            base = 16;
            at = 2;
        } else if (s.data[1] == 'b' || s.data[1] == 'B') {
            base = 2;
            at = 2;
        }
    }
    bool any = false;
    for (; at < s.size; ++at) {
        char c = s.data[at];
        if (c == '_')
            continue;
        int digit = c >= '0' && c <= '9'   ? c - '0'
                    : c >= 'a' && c <= 'f' ? c - 'a' + 10
                    : c >= 'A' && c <= 'F' ? c - 'A' + 10
                                           : -1;
        if (digit < 0 || digit >= base)
            { y->status = y1_rt_error(y->ctx,Y1_ERROR_RANGE,"invalid integer literal"); return (Y1Int){0}; }
        r = rt_int_op(y, "*", r, y1_int(base));
        r = add(y, r, y1_int(digit));
        any = true;
    }
    if (!any)
        { y->status = y1_rt_error(y->ctx,Y1_ERROR_RANGE,"integer requires digits"); return (Y1Int){0}; }
    return r;
}
static Y1String rt_int_text(IntOperation *y, Y1Int a) {
    char out[160];
    size_t n = 0;
    bool negative = a.negative;
    a.negative = false;
    do {
        Y1Int q, r;
        divmod(y, a, y1_int(10), &q, &r);
        out[n++] = (char)('0' + r.words[0]);
        a = q;
    } while (!y1_int_zero(a));
    if (negative)
        out[n++] = '-';
    char *text = y1_alloc(y->ctx, n + 1);
    if (!text) { y->status = Y1_ERROR_MEMORY; return (Y1String){0}; }
    for (size_t i = 0; i < n; ++i)
        text[i] = out[n - 1 - i];
    return (Y1String){text, n};
}
double y1_int_real(Y1Int a) {
    double out = 0;
    for (int i = 15; i >= 0; --i)
        out = out * 4294967296.0 + a.words[i];
    return a.negative ? -out : out;
}
static Y1Int rt_int_from_real(IntOperation *y, double a) {
    if (!isfinite(a))
        { y->status = y1_rt_error(y->ctx,Y1_ERROR_RANGE,"non-finite integer conversion"); return (Y1Int){0}; }
    Y1Int out = {0};
    out.negative = a < 0;
    a = fabs(trunc(a));
    int exponent;
    double fraction = frexp(a, &exponent);
    if (exponent > 512)
        { y->status = y1_rt_error(y->ctx,Y1_ERROR_RANGE,"integer conversion overflow"); return (Y1Int){0}; }
    for (int bit = exponent - 1; bit >= 0; --bit) {
        fraction *= 2;
        if (fraction >= 1) {
            out.words[bit / 32] |= UINT32_C(1) << (bit % 32);
            fraction -= 1;
        }
    }
    if (y1_int_zero(out))
        out.negative = false;
    return out;
}

Y1Status y1_int_op(Y1Context *ctx,const char *op,Y1Int a,Y1Int b,Y1Int *out) {
    const char *operators[]={"+","-","*","/","%","<<",">>","&","|","^"};
    bool found=false;
    for(size_t i=0;i<sizeof(operators)/sizeof(*operators);++i)
        if(!strcmp(op,operators[i])) found=true;
    if(!found) return y1_rt_error(ctx,Y1_ERROR_ARGUMENT,"unknown integer operator");
    IntOperation operation={ctx,Y1_OK};
    Y1Int result=rt_int_op(&operation,op,a,b);
    if(!operation.status) *out=result;
    return operation.status;
}
Y1Status y1_int_parse(Y1Context *ctx,Y1String text,Y1Int *out) {
    IntOperation operation={ctx,Y1_OK};
    Y1Int result=rt_int_parse(&operation,text);
    if(!operation.status) *out=result;
    return operation.status;
}
Y1Status y1_int_text(Y1Context *ctx,Y1Int value,Y1String *out) {
    IntOperation operation={ctx,Y1_OK};
    Y1String result=rt_int_text(&operation,value);
    if(!operation.status) *out=result;
    return operation.status;
}
Y1Status y1_int_from_real(Y1Context *ctx,double value,Y1Int *out) {
    IntOperation operation={ctx,Y1_OK};
    Y1Int result=rt_int_from_real(&operation,value);
    if(!operation.status) *out=result;
    return operation.status;
}

/* Pointer ABI for native backends without an integer register wider than 64 bits.
   Values are immutable and owned by the runtime context. Null represents zero. */
static Y1Int native_integer(const Y1Int *value) {
    return value ? *value : (Y1Int){0};
}

static Y1Status native_integer_result(Y1Context *ctx, Y1Int value, int width,
                                      uint32_t sign, Y1Int **out) {
    if (!y1_int_fits(value, width, sign != 0))
        return y1_rt_error(ctx, Y1_ERROR_RANGE, "integer overflow");
    if (y1_int_zero(value)) {
        *out = NULL;
        return Y1_OK;
    }
    *out = y1_alloc(ctx, sizeof(**out));
    if (!*out)
        return y1_rt_error(ctx, Y1_ERROR_MEMORY, "allocation failed");
    **out = value;
    return Y1_OK;
}

Y1Status y1_qbe_int_parse(Y1Context *ctx, const Y1String *text, int width,
                         uint32_t sign, Y1Int **out) {
    Y1Int value;
    Y1Status status = y1_int_parse(ctx, *text, &value);
    return status ? status : native_integer_result(ctx, value, width, sign, out);
}

Y1Status y1_qbe_int_from_bits(Y1Context *ctx, uint64_t bits, uint32_t signed_input,
                              int width, uint32_t sign, Y1Int **out) {
    Y1Int value = {0};
    value.negative = signed_input && bits >> 63;
    uint64_t magnitude = value.negative ? UINT64_C(0) - bits : bits;
    value.words[0] = (uint32_t)magnitude;
    value.words[1] = (uint32_t)(magnitude >> 32);
    return native_integer_result(ctx, value, width, sign, out);
}

Y1Status y1_qbe_int_from_float(Y1Context *ctx, double input, int width,
                               uint32_t sign, Y1Int **out) {
    Y1Int value;
    Y1Status status = y1_int_from_real(ctx, input, &value);
    return status ? status : native_integer_result(ctx, value, width, sign, out);
}

Y1Status y1_qbe_int_convert(Y1Context *ctx, Y1Int *value, int width,
                            uint32_t sign, Y1Int **out) {
    if (!y1_int_fits(native_integer(value), width, sign != 0))
        return y1_rt_error(ctx, Y1_ERROR_RANGE, "integer conversion outside target range");
    *out = value;
    return Y1_OK;
}

Y1Status y1_qbe_int_to_bits(Y1Context *ctx, const Y1Int *input, int width,
                            uint32_t sign, uint64_t *out) {
    Y1Int value = native_integer(input);
    if (!y1_int_fits(value, width, sign != 0))
        return y1_rt_error(ctx, Y1_ERROR_RANGE, "integer conversion outside target range");
    uint64_t magnitude = (uint64_t)value.words[1] << 32 | value.words[0];
    *out = value.negative ? UINT64_C(0) - magnitude : magnitude;
    return Y1_OK;
}

double y1_qbe_int_real(const Y1Int *value) { return y1_int_real(native_integer(value)); }

int y1_qbe_int_compare(const Y1Int *left, const Y1Int *right) {
    return y1_int_compare(native_integer(left), native_integer(right));
}

Y1Status y1_qbe_int_not(Y1Context *ctx, const Y1Int *input, int width,
                       uint32_t sign, Y1Int **out) {
    Y1Int mask = y1_int(-1);
    if (!sign) {
        mask = (Y1Int){0};
        for (int i = 0; i < width / 32; ++i)
            mask.words[i] = UINT32_MAX;
    }
    Y1Int value;
    Y1Status status = y1_int_op(ctx, "-", mask, native_integer(input), &value);
    return status ? status : native_integer_result(ctx, value, width, sign, out);
}

Y1Status y1_qbe_int_binary(Y1Context *ctx, const Y1String *operation, const Y1Int *left,
                          const Y1Int *right, int width, uint32_t sign, Y1Int **out) {
    if (!operation->size || operation->size > 2)
        return y1_rt_error(ctx, Y1_ERROR_ARGUMENT, "unknown integer operator");
    char op[3] = {0};
    memcpy(op, operation->data, operation->size);
    Y1Int a = native_integer(left), b = native_integer(right), value;
    if ((op[0] == '<' || op[0] == '>') &&
        (!y1_int_fits(b, 9, false) || b.words[0] >= (uint32_t)width))
        return y1_rt_error(ctx, Y1_ERROR_RANGE, "invalid shift count");
    if (op[0] == '<' && a.negative)
        return y1_rt_error(ctx, Y1_ERROR_RANGE, "left shift requires nonnegative value");
    Y1Status status = y1_int_op(ctx, op, a, b, &value);
    return status ? status : native_integer_result(ctx, value, width, sign, out);
}
