#include "internal.h"
#include <string.h>
#include <limits.h>
typedef struct { uint32_t code, text[4]; size_t size; } CaseEntry;
#include "case.inc"
static const CaseEntry *mapping(uint32_t code, const CaseEntry *table, size_t n) {
    size_t a = 0, b = n;
    while (a < b) { size_t m = (a + b) / 2; if (table[m].code < code) a = m + 1; else b = m; }
    return a < n && table[a].code == code ? table + a : NULL;
}
static Y1Status scalars(Y1Context *ctx, Y1String text, uint32_t **out, size_t *count) {
    if (text.size > SIZE_MAX / sizeof(uint32_t) - 1)
        return y1_rt_error(ctx, Y1_ERROR_MEMORY, "allocation overflow");
    uint32_t *s = y1_alloc(ctx, (text.size + 1) * sizeof(*s));
    if (!s) return Y1_ERROR_MEMORY;
    size_t at = 0, n = 0;
    while (at < text.size) {
        Y1Status status = y1_utf8_decode(ctx, text, &at, s + n);
        if (status) { y1_free(ctx, s); return status; }
        ++n;
    }
    *out = s; *count = n;
    return Y1_OK;
}
static bool ascii_text(Y1String text) {
    for (size_t i = 0; i < text.size; ++i)
        if ((unsigned char)text.data[i] >= 0x80)
            return false;
    return true;
}
Y1Status y1_str_length(Y1Context *ctx, Y1String text, int32_t *out) {
    size_t at = 0; uint32_t scalar; int32_t n = 0;
    while (at < text.size) {
        Y1Status status = y1_utf8_decode(ctx, text, &at, &scalar);
        if (status) return status;
        if (n == INT32_MAX) return y1_rt_error(ctx, Y1_ERROR_RANGE, "string length overflow");
        ++n;
    }
    *out = n; return Y1_OK;
}
Y1Status y1_str_reverse(Y1Context *ctx, Y1String text, Y1String *out) {
    uint32_t *s; size_t n;
    Y1Status status = scalars(ctx, text, &s, &n);
    if (status) return status;
    for (size_t i = 0; i < n / 2; ++i) { uint32_t t = s[i]; s[i] = s[n-i-1]; s[n-i-1] = t; }
    status = y1_utf8_encode(ctx, s, n, out); y1_free(ctx, s); return status;
}
Y1Status y1_str_substr(Y1Context *ctx, Y1String text, int64_t start, int64_t count,
                        bool has_count, Y1String *out) {
    uint32_t *s = NULL;
    size_t n = text.size;
    bool ascii = ascii_text(text);
    Y1Status status = Y1_OK;
    if (!ascii) {
        status = scalars(ctx, text, &s, &n);
        if (status) return status;
    }
    if (n > INT64_MAX) { status = y1_rt_error(ctx, Y1_ERROR_RANGE, "string length overflow"); goto done; }
    if (start < 0) start += (int64_t)n;
    if (start < 0 || start > (int64_t)n) {
        status = y1_rt_error(ctx, Y1_ERROR_RANGE, "substring offset out of bounds"); goto done;
    }
    if (!has_count) count = (int64_t)n - start;
    else if (count < 0) count += (int64_t)n - start;
    if (count < 0) { status = y1_rt_error(ctx, Y1_ERROR_RANGE, "substring end precedes start"); goto done; }
    if (count > (int64_t)n - start) count = (int64_t)n - start;
    if (ascii) {
        const char *begin = start ? text.data + start : text.data;
        status = y1_rt_copy(ctx, (Y1String){begin, (size_t)count}, out);
    } else {
        status = y1_utf8_encode(ctx, s + start, (size_t)count, out);
    }
done:
    y1_free(ctx, s); return status;
}
static Y1Status find_ascii(Y1Context *ctx, Y1String text, Y1String needle, uint64_t start,
                           bool reverse, int32_t *out) {
    *out = -1;
    if (needle.size > text.size) return Y1_OK;
    size_t last = text.size - needle.size;
    if (!reverse && start > last) return Y1_OK;
    size_t at = reverse && start > last ? last : (size_t)start;
    for (;;) {
        if (!needle.size || (text.data[at] == needle.data[0] &&
            !memcmp(text.data + at, needle.data, needle.size))) {
            if (at > INT32_MAX) return y1_rt_error(ctx, Y1_ERROR_RANGE, "string index overflow");
            *out = (int32_t)at;
            return Y1_OK;
        }
        if (reverse ? at == 0 : at == last) return Y1_OK;
        if (reverse) --at;
        else ++at;
    }
}
static Y1Status find(Y1Context *ctx, Y1String text, Y1String needle, int64_t start,
                      bool reverse, int32_t *out) {
    if (start < 0) start = 0;
    if (ascii_text(needle) && ascii_text(text))
        return find_ascii(ctx, text, needle, (uint64_t)start, reverse, out);
    uint32_t *s, *t; size_t n, m;
    Y1Status status = scalars(ctx, text, &s, &n);
    if (status) return status;
    status = scalars(ctx, needle, &t, &m);
    if (status) { y1_free(ctx, s); return status; }
    *out = -1;
    for (size_t i = 0; i <= n && m <= n-i; ++i) {
        if ((reverse ? i <= (uint64_t)start : i >= (uint64_t)start) && !memcmp(s+i, t, m*sizeof(*s))) {
            if (i > INT32_MAX) { status = y1_rt_error(ctx, Y1_ERROR_RANGE, "string index overflow"); break; }
            *out = (int32_t)i; if (!reverse) break;
        }
    }
    y1_free(ctx, s); y1_free(ctx, t); return status;
}
Y1Status y1_str_index(Y1Context *ctx, Y1String text, Y1String needle, int64_t start, int32_t *out) {
    return find(ctx, text, needle, start, false, out);
}
Y1Status y1_str_rindex(Y1Context *ctx, Y1String text, Y1String needle, int64_t start, int32_t *out) {
    return find(ctx, text, needle, start, true, out);
}
Y1Status y1_str_join(Y1Context *ctx, Y1String sep, const Y1String *pieces, size_t count, Y1String *out) {
    size_t n = 0; int32_t ignored;
    Y1Status status = y1_str_length(ctx, sep, &ignored);
    if (status) return status;
    for (size_t i = 0; i < count; ++i) {
        status = y1_str_length(ctx, pieces[i], &ignored);
        if (status) return status;
        size_t extra = i ? sep.size : 0;
        if (extra > SIZE_MAX - n || pieces[i].size >= SIZE_MAX - n - extra)
            return y1_rt_error(ctx, Y1_ERROR_MEMORY, "allocation overflow");
        n += extra + pieces[i].size;
    }
    char *s = y1_alloc(ctx, n + 1); if (!s) return Y1_ERROR_MEMORY;
    size_t at = 0;
    for (size_t i = 0; i < count; ++i) {
        if (i && sep.size) { memcpy(s+at, sep.data, sep.size); at += sep.size; }
        if (pieces[i].size) memcpy(s+at, pieces[i].data, pieces[i].size);
        at += pieces[i].size;
    }
    *out = (Y1String){s,n}; return Y1_OK;
}
static Y1Status change_case(Y1Context *ctx, Y1String text, const CaseEntry *table,
                             size_t entries, bool first, Y1String *result) {
    uint32_t *s; size_t n;
    Y1Status status = scalars(ctx, text, &s, &n);
    if (status) return status;
    if (n > (SIZE_MAX / sizeof(uint32_t) - 1) / 4) {
        y1_free(ctx,s); return y1_rt_error(ctx,Y1_ERROR_MEMORY,"allocation overflow");
    }
    uint32_t *out = y1_alloc(ctx, (n*4+1)*sizeof(*out));
    if (!out) { y1_free(ctx,s); return Y1_ERROR_MEMORY; }
    size_t z = 0;
    for (size_t i = 0; i < n; ++i) {
        const CaseEntry *map = first && i ? NULL : mapping(s[i], table, entries);
        if (map) for (size_t j = 0; j < map->size; ++j) out[z++] = map->text[j];
        else out[z++] = s[i];
    }
    status = y1_utf8_encode(ctx, out, z, result);
    y1_free(ctx,s); y1_free(ctx,out); return status;
}
#define CASE_FN(name, table, first) \
Y1Status y1_str_##name(Y1Context *ctx, Y1String text, Y1String *out) { \
    return change_case(ctx,text,table,sizeof(table)/sizeof(*table),first,out); \
}
CASE_FN(lc,case_lower,false)
CASE_FN(uc,case_upper,false)
CASE_FN(fc,case_casefold,false)
CASE_FN(lcfirst,case_lower,true)
CASE_FN(ucfirst,case_title,true)
Y1Status y1_str_chop(Y1Context *ctx, Y1String text, Y1String *out, uint32_t *removed) {
    uint32_t *s; size_t n;
    Y1Status status = scalars(ctx,text,&s,&n);
    if (status) return status;
    uint32_t ch = n ? s[--n] : 0x110000;
    status = y1_utf8_encode(ctx,s,n,out);
    if (!status) *removed = ch;
    y1_free(ctx,s); return status;
}
Y1Status y1_str_chomp(Y1Context *ctx, Y1String text, Y1String *out, int32_t *removed) {
    uint32_t *s; size_t n; int32_t count = 0;
    Y1Status status = scalars(ctx,text,&s,&n);
    if (status) return status;
    if (n && (s[n-1] == '\n' || s[n-1] == '\r')) {
        uint32_t last = s[--n]; count = 1;
        if (last == '\n' && n && s[n-1] == '\r') { --n; ++count; }
    }
    status = y1_utf8_encode(ctx,s,n,out);
    if (!status) *removed = count;
    y1_free(ctx,s); return status;
}
