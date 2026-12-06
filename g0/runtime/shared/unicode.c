#include "internal.h"
Y1Status y1_utf8_decode(Y1Context *ctx, Y1String text, size_t *offset, uint32_t *out) {
    if (*offset >= text.size)
        return y1_rt_error(ctx, Y1_ERROR_UTF8, "unexpected end of UTF-8");
    unsigned char c = (unsigned char)text.data[(*offset)++];
    uint32_t value = c, min = 0;
    int n = 0;
    if (c < 128) { *out = c; return Y1_OK; }
    if (c >= 0xc2 && c <= 0xdf) {
        n = 1;
        value = c & 31;
        min = 128;
    } else if (c >= 0xe0 && c <= 0xef) {
        n = 2;
        value = c & 15;
        min = 2048;
    } else if (c >= 0xf0 && c <= 0xf4) {
        n = 3;
        value = c & 7;
        min = 65536;
    } else
        return y1_rt_error(ctx, Y1_ERROR_UTF8, "invalid UTF-8");
    while (n--) {
        if (*offset >= text.size)
            return y1_rt_error(ctx, Y1_ERROR_UTF8, "truncated UTF-8");
        c = (unsigned char)text.data[(*offset)++];
        if ((c & 192) != 128)
            return y1_rt_error(ctx, Y1_ERROR_UTF8, "invalid UTF-8 continuation");
        value = value * 64 + (c & 63);
    }
    if (value < min || value > 0x10ffff || (value >= 0xd800 && value <= 0xdfff))
        return y1_rt_error(ctx, Y1_ERROR_UTF8, "invalid Unicode scalar");
    *out = value;
    return Y1_OK;
}
Y1Status y1_utf8_encode(Y1Context *ctx, const uint32_t *s, size_t n, Y1String *result) {
    if (n > (SIZE_MAX - 1) / 4) return y1_rt_error(ctx, Y1_ERROR_MEMORY, "allocation overflow");
    char *out = y1_alloc(ctx, n * 4 + 1);
    if (!out) return Y1_ERROR_MEMORY;
    size_t z = 0;
    for (size_t i = 0; i < n; ++i) {
        uint32_t c = s[i];
        if (c > 0x10ffff || (c >= 0xd800 && c <= 0xdfff)) {
            y1_free(ctx, out);
            return y1_rt_error(ctx, Y1_ERROR_UTF8, "invalid Unicode scalar");
        }
        if (c < 128)
            out[z++] = (char)c;
        else if (c < 2048) {
            out[z++] = (char)(192 | (c >> 6));
            out[z++] = (char)(128 | (c & 63));
        } else if (c < 65536) {
            out[z++] = (char)(224 | (c >> 12));
            out[z++] = (char)(128 | ((c >> 6) & 63));
            out[z++] = (char)(128 | (c & 63));
        } else {
            out[z++] = (char)(240 | (c >> 18));
            out[z++] = (char)(128 | ((c >> 12) & 63));
            out[z++] = (char)(128 | ((c >> 6) & 63));
            out[z++] = (char)(128 | (c & 63));
        }
    }
    *result = (Y1String){out, z};
    return Y1_OK;
}
