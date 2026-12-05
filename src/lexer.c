#include "lexer.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct lexer {
    const char *filename;
    const char *src;
    size_t len;
    size_t i;
    uint32_t line;
    uint32_t col;
    yy_arena *arena;
    yy_token *toks;
    size_t ntoks;
    size_t cap;
    yy_error *err_head;
    yy_error **err_tail;
    int nerrors;
} lexer;

static int is_digit(unsigned char c) {
    return c >= '0' && c <= '9';
}

static int is_alpha(unsigned char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

static int is_ident_start(unsigned char c) {
    return is_alpha(c) || c == '_';
}

static int is_ident_cont(unsigned char c) {
    return is_ident_start(c) || is_digit(c);
}

static int hex_val(unsigned char c) {
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
    if (c >= 'A' && c <= 'F') {
        return c - 'A' + 10;
    }
    return -1;
}

static void lex_error(lexer *lx, uint32_t line, uint32_t col, const char *fmt, ...) {
    char buf[512];
    va_list ap;
    yy_error *e;
    if (lx->nerrors > 64) {
        return;
    }
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    e = (yy_error *)yy_arena_alloc(lx->arena, sizeof(*e), 8);
    if (!e) {
        return;
    }
    e->line = line;
    e->col = col;
    e->message = yy_arena_cstr(lx->arena, buf);
    e->next = NULL;
    *lx->err_tail = e;
    lx->err_tail = &e->next;
    lx->nerrors++;
}

static unsigned char at(const lexer *lx, size_t i) {
    if (i >= lx->len) {
        return 0;
    }
    return (unsigned char)lx->src[i];
}

static void bump_byte(lexer *lx) {
    unsigned char c;
    if (lx->i >= lx->len) {
        return;
    }
    c = (unsigned char)lx->src[lx->i];
    lx->i++;
    if (c == '\r') {
        if (lx->i < lx->len && (unsigned char)lx->src[lx->i] == '\n') {
            lx->i++;
        }
        lx->line++;
        lx->col = 1;
        return;
    }
    if (c == '\n') {
        lx->line++;
        lx->col = 1;
        return;
    }
    lx->col++;
}

/* Decode one UTF-8 scalar at lx->i. On failure reports an error, consumes
   one byte, and returns 0. `*cp` is the scalar; empty-char is not used here. */
static int decode_utf8(lexer *lx, uint32_t *cp) {
    unsigned char c;
    size_t need;
    uint32_t v;
    size_t k;
    uint32_t line, col;
    if (lx->i >= lx->len) {
        *cp = 0;
        return 0;
    }
    c = (unsigned char)lx->src[lx->i];
    line = lx->line;
    col = lx->col;
    if (c < 0x80) {
        *cp = c;
        bump_byte(lx);
        return 1;
    }
    if ((c & 0xE0) == 0xC0) {
        need = 2;
        v = c & 0x1F;
    } else if ((c & 0xF0) == 0xE0) {
        need = 3;
        v = c & 0x0F;
    } else if ((c & 0xF8) == 0xF0) {
        need = 4;
        v = c & 0x07;
    } else {
        lex_error(lx, line, col, "invalid UTF-8 byte");
        bump_byte(lx);
        *cp = 0;
        return 0;
    }
    if (lx->i + need > lx->len) {
        lex_error(lx, line, col, "truncated UTF-8 sequence");
        bump_byte(lx);
        *cp = 0;
        return 0;
    }
    for (k = 1; k < need; k++) {
        unsigned char cc = (unsigned char)lx->src[lx->i + k];
        if ((cc & 0xC0) != 0x80) {
            lex_error(lx, line, col, "invalid UTF-8 sequence");
            bump_byte(lx);
            *cp = 0;
            return 0;
        }
        v = (v << 6) | (cc & 0x3F);
    }
    /* Reject overlong encodings and surrogates / out-of-range scalars. */
    if ((need == 2 && v < 0x80) || (need == 3 && v < 0x800) ||
        (need == 4 && v < 0x10000) || v > 0x10FFFF ||
        (v >= 0xD800 && v <= 0xDFFF)) {
        lex_error(lx, line, col, "invalid Unicode scalar in source");
        bump_byte(lx);
        *cp = 0;
        return 0;
    }
    *cp = v;
    lx->i += need;
    lx->col++;
    return 1;
}

static void push_tok(lexer *lx, yy_token tok) {
    if (lx->ntoks + 1 >= lx->cap) {
        size_t ncap = lx->cap ? lx->cap * 2 : 128;
        yy_token *p = (yy_token *)realloc(lx->toks, ncap * sizeof(yy_token));
        if (!p) {
            return;
        }
        lx->toks = p;
        lx->cap = ncap;
    }
    lx->toks[lx->ntoks++] = tok;
}

static yy_token bare(lexer *lx, int kind, uint32_t line, uint32_t col, size_t begin) {
    yy_token t;
    memset(&t, 0, sizeof(t));
    t.kind = kind;
    t.line = line;
    t.col = col;
    t.offset = (uint32_t)begin;
    t.length = (uint32_t)(lx->i - begin);
    return t;
}

static int keyword_kind(const char *s, size_t n) {
    /* Linear scan is fine: the keyword set is small and fixed. */
    static const struct {
        const char *s;
        int kind;
    } kws[] = {
        {"as", YY_AS},
        {"bool", YY_BOOL_KW},
        {"break", YY_BREAK},
        {"case", YY_CASE},
        {"char", YY_CHAR_KW},
        {"class", YY_CLASS},
        {"const", YY_CONST},
        {"continue", YY_CONTINUE},
        {"default", YY_DEFAULT},
        {"else", YY_ELSE},
        {"f32", YY_F32_KW},
        {"f64", YY_F64_KW},
        {"false", YY_FALSE},
        {"fn", YY_FN},
        {"for", YY_FOR},
        {"i128", YY_I128},
        {"i16", YY_I16},
        {"i256", YY_I256},
        {"i32", YY_I32},
        {"i64", YY_I64},
        {"i8", YY_I8},
        {"if", YY_IF},
        {"import", YY_IMPORT},
        {"in", YY_IN},
        {"new", YY_NEW},
        {"nil", YY_NIL},
        {"return", YY_RETURN},
        {"sizeof", YY_SIZEOF},
        {"str", YY_STR_KW},
        {"struct", YY_STRUCT},
        {"switch", YY_SWITCH},
        {"this", YY_THIS},
        {"true", YY_TRUE},
        {"u128", YY_U128},
        {"u16", YY_U16},
        {"u256", YY_U256},
        {"u32", YY_U32},
        {"u64", YY_U64},
        {"u8", YY_U8},
        {"using", YY_USING},
        {"while", YY_WHILE},
    };
    size_t i;
    for (i = 0; i < sizeof(kws) / sizeof(kws[0]); i++) {
        size_t m = strlen(kws[i].s);
        if (m == n && memcmp(kws[i].s, s, n) == 0) {
            return kws[i].kind;
        }
    }
    return 0;
}

static int is_reserved(const char *s, size_t n) {
    static const char *rs[] = {
        "Self", "and", "async", "await", "box", "enum", "extern", "from",
        "goto", "impl", "let", "match", "mut", "or", "pointer", "ptr",
        "pub", "ref", "self", "tie", "trait", "union", "var", "void",
        "where", "yield",
    };
    size_t i;
    for (i = 0; i < sizeof(rs) / sizeof(rs[0]); i++) {
        size_t m = strlen(rs[i]);
        if (m == n && memcmp(rs[i], s, n) == 0) {
            return 1;
        }
    }
    return 0;
}

static void lex_ident(lexer *lx) {
    size_t begin = lx->i;
    uint32_t line = lx->line;
    uint32_t col = lx->col;
    yy_token t;
    int kind;
    bump_byte(lx);
    while (lx->i < lx->len && is_ident_cont(at(lx, lx->i))) {
        bump_byte(lx);
    }
    t = bare(lx, YY_IDENT, line, col, begin);
    if (t.length == 1 && lx->src[begin] == '_') {
        t.kind = YY_PLACE;
        push_tok(lx, t);
        return;
    }
    kind = keyword_kind(lx->src + begin, t.length);
    if (kind) {
        t.kind = kind;
        push_tok(lx, t);
        return;
    }
    if (is_reserved(lx->src + begin, t.length)) {
        t.kind = YY_RESERVED;
        t.text = yy_arena_str(lx->arena, lx->src + begin, t.length);
        t.text_len = t.length;
        lex_error(lx, line, col, "reserved word '%.*s' cannot be used as an identifier",
                  (int)t.length, lx->src + begin);
        push_tok(lx, t);
        return;
    }
    t.text = yy_arena_str(lx->arena, lx->src + begin, t.length);
    t.text_len = t.length;
    push_tok(lx, t);
}

static int fits_u64_digits(const char *d, size_t n, uint64_t *out) {
    uint64_t v = 0;
    size_t i;
    if (n == 0) {
        return 0;
    }
    for (i = 0; i < n; i++) {
        unsigned dig = (unsigned)(d[i] - '0');
        if (v > (UINT64_MAX - dig) / 10) {
            return 0;
        }
        v = v * 10 + dig;
    }
    *out = v;
    return 1;
}

static void lex_dollar(lexer *lx) {
    uint32_t line = lx->line;
    uint32_t col = lx->col;
    size_t begin = lx->i;
    yy_token t;
    bump_byte(lx); /* $ */
    if (at(lx, lx->i) == '#') {
        bump_byte(lx);
        t = bare(lx, YY_DOLLAR_COUNT, line, col, begin);
        t.text = yy_arena_cstr(lx->arena, "$#");
        t.text_len = 2;
        push_tok(lx, t);
        return;
    }
    if (at(lx, lx->i) == '*') {
        bump_byte(lx);
        t = bare(lx, YY_ERROR, line, col, begin);
        lex_error(lx, line, col, "'$*' is not valid in y0");
        push_tok(lx, t);
        return;
    }
    if (!is_digit(at(lx, lx->i))) {
        if (lx->i < lx->len && is_ident_start(at(lx, lx->i))) {
            lex_error(lx, line, col, "identifiers cannot start with '$'");
        } else {
            lex_error(lx, line, col, "'$' must be followed by digits or '#'");
        }
        t = bare(lx, YY_ERROR, line, col, begin);
        push_tok(lx, t);
        return;
    }
    {
        size_t ds = lx->i;
        while (is_digit(at(lx, lx->i))) {
            bump_byte(lx);
        }
        if (lx->i - ds > 1 && lx->src[ds] == '0') {
            lex_error(lx, line, col, "'$%.*s' has a leading zero",
                      (int)(lx->i - ds), lx->src + ds);
            t = bare(lx, YY_ERROR, line, col, begin);
            push_tok(lx, t);
            return;
        }
        t = bare(lx, YY_DOLLAR, line, col, begin);
        t.text = yy_arena_str(lx->arena, lx->src + ds, lx->i - ds);
        t.text_len = lx->i - ds;
        if (fits_u64_digits(t.text, t.text_len, &t.uval)) {
            t.has_uval = 1;
        }
        push_tok(lx, t);
    }
}

static void append_utf8(char **buf, size_t *len, size_t *cap, uint32_t cp) {
    unsigned char tmp[4];
    size_t n = 0;
    size_t i;
    if (cp < 0x80) {
        tmp[0] = (unsigned char)cp;
        n = 1;
    } else if (cp < 0x800) {
        tmp[0] = (unsigned char)(0xC0 | (cp >> 6));
        tmp[1] = (unsigned char)(0x80 | (cp & 0x3F));
        n = 2;
    } else if (cp < 0x10000) {
        tmp[0] = (unsigned char)(0xE0 | (cp >> 12));
        tmp[1] = (unsigned char)(0x80 | ((cp >> 6) & 0x3F));
        tmp[2] = (unsigned char)(0x80 | (cp & 0x3F));
        n = 3;
    } else {
        tmp[0] = (unsigned char)(0xF0 | (cp >> 18));
        tmp[1] = (unsigned char)(0x80 | ((cp >> 12) & 0x3F));
        tmp[2] = (unsigned char)(0x80 | ((cp >> 6) & 0x3F));
        tmp[3] = (unsigned char)(0x80 | (cp & 0x3F));
        n = 4;
    }
    if (*len + n + 1 > *cap) {
        size_t ncap = *cap ? *cap * 2 : 32;
        char *p;
        while (ncap < *len + n + 1) {
            ncap *= 2;
        }
        p = (char *)realloc(*buf, ncap);
        if (!p) {
            return;
        }
        *buf = p;
        *cap = ncap;
    }
    for (i = 0; i < n; i++) {
        (*buf)[(*len)++] = (char)tmp[i];
    }
}

static int lex_escape(lexer *lx, uint32_t *cp) {
    unsigned char c;
    uint32_t line, col;
    /* lx->i points at the backslash. */
    line = lx->line;
    col = lx->col;
    bump_byte(lx);
    if (lx->i >= lx->len) {
        lex_error(lx, line, col, "unterminated escape");
        return 0;
    }
    c = at(lx, lx->i);
    if (c == '\n' || c == '\r') {
        lex_error(lx, line, col, "unterminated escape");
        return 0;
    }
    bump_byte(lx);
    switch (c) {
    case 'n':
        *cp = '\n';
        return 1;
    case 'r':
        *cp = '\r';
        return 1;
    case 't':
        *cp = '\t';
        return 1;
    case '\\':
        *cp = '\\';
        return 1;
    case '\'':
        *cp = '\'';
        return 1;
    case '"':
        *cp = '"';
        return 1;
    case '0':
        *cp = 0;
        return 1;
    case 'u': {
        uint32_t v = 0;
        int digits = 0;
        if (at(lx, lx->i) != '{') {
            lex_error(lx, line, col, "unicode escape must be \\u{...}");
            return 0;
        }
        bump_byte(lx);
        while (hex_val(at(lx, lx->i)) >= 0) {
            int h = hex_val(at(lx, lx->i));
            if (digits >= 6) {
                lex_error(lx, line, col, "unicode escape has too many digits");
                return 0;
            }
            v = (v << 4) | (uint32_t)h;
            digits++;
            bump_byte(lx);
        }
        if (at(lx, lx->i) != '}') {
            lex_error(lx, line, col, "unicode escape is missing '}'");
            return 0;
        }
        bump_byte(lx);
        if (digits == 0) {
            lex_error(lx, line, col, "unicode escape is empty");
            return 0;
        }
        if (v > 0x10FFFF || (v >= 0xD800 && v <= 0xDFFF)) {
            lex_error(lx, line, col, "unicode escape is not a scalar value");
            return 0;
        }
        *cp = v;
        return 1;
    }
    default:
        lex_error(lx, line, col, "unknown escape '\\%c'", c);
        return 0;
    }
}

static void lex_char(lexer *lx) {
    uint32_t line = lx->line;
    uint32_t col = lx->col;
    size_t begin = lx->i;
    int scalars = 0;
    int ok = 1;
    uint32_t only = 0;
    yy_token t;
    bump_byte(lx); /* opening ' */
    while (lx->i < lx->len) {
        unsigned char c = at(lx, lx->i);
        uint32_t cp = 0;
        if (c == '\'') {
            break;
        }
        if (c == '\n' || c == '\r') {
            lex_error(lx, lx->line, lx->col, "newline in character literal");
            ok = 0;
            break;
        }
        if (c == '\\') {
            if (!lex_escape(lx, &cp)) {
                ok = 0;
                break;
            }
        } else {
            if (!decode_utf8(lx, &cp)) {
                ok = 0;
                break;
            }
        }
        scalars++;
        only = cp;
        if (scalars > 1) {
            /* Keep scanning so the closing quote is consumed, but remember. */
        }
    }
    if (lx->i < lx->len && at(lx, lx->i) == '\'') {
        bump_byte(lx);
    } else if (ok) {
        lex_error(lx, line, col, "unterminated character literal");
        ok = 0;
    }
    if (ok && scalars > 1) {
        lex_error(lx, line, col, "character literal must be one scalar or empty");
        ok = 0;
    }
    t = bare(lx, ok ? YY_CHAR : YY_ERROR, line, col, begin);
    if (ok && scalars == 0) {
        t.aux = 1; /* empty char '' */
        t.has_uval = 0;
    } else if (ok) {
        t.uval = only;
        t.has_uval = 1;
    }
    push_tok(lx, t);
}

static void lex_string(lexer *lx) {
    uint32_t line = lx->line;
    uint32_t col = lx->col;
    size_t begin = lx->i;
    char *buf = NULL;
    size_t blen = 0;
    size_t bcap = 0;
    int ok = 1;
    yy_token t;
    bump_byte(lx); /* opening " */
    while (lx->i < lx->len) {
        unsigned char c = at(lx, lx->i);
        uint32_t cp = 0;
        if (c == '"') {
            break;
        }
        if (c == '\n' || c == '\r') {
            lex_error(lx, lx->line, lx->col, "newline in string literal");
            ok = 0;
            break;
        }
        if (c == '\\') {
            if (!lex_escape(lx, &cp)) {
                ok = 0;
                break;
            }
        } else {
            if (!decode_utf8(lx, &cp)) {
                ok = 0;
                break;
            }
        }
        if (ok) {
            append_utf8(&buf, &blen, &bcap, cp);
        }
    }
    if (lx->i < lx->len && at(lx, lx->i) == '"') {
        bump_byte(lx);
    } else if (ok) {
        lex_error(lx, line, col, "unterminated string literal");
        ok = 0;
    }
    t = bare(lx, ok ? YY_STRING : YY_ERROR, line, col, begin);
    if (ok) {
        t.text = yy_arena_str(lx->arena, buf ? buf : "", blen);
        t.text_len = blen;
    }
    free(buf);
    push_tok(lx, t);
}

static int take_underscored_digits(lexer *lx, int (*is_dig)(unsigned char),
                                   char **digits, size_t *nd, int *bad) {
    /* Reads digits and single interior underscores into *digits (malloc). */
    size_t cap = 16;
    size_t n = 0;
    int prev_us = 1; /* leading underscore is illegal */
    int any = 0;
    char *buf = (char *)malloc(cap);
    if (!buf) {
        *bad = 1;
        *digits = NULL;
        *nd = 0;
        return 0;
    }
    while (lx->i < lx->len) {
        unsigned char c = at(lx, lx->i);
        if (c == '_') {
            if (prev_us) {
                *bad = 1;
            }
            prev_us = 1;
            bump_byte(lx);
            continue;
        }
        if (!is_dig(c)) {
            break;
        }
        if (n + 1 >= cap) {
            char *p;
            cap *= 2;
            p = (char *)realloc(buf, cap);
            if (!p) {
                free(buf);
                *bad = 1;
                *digits = NULL;
                *nd = 0;
                return 0;
            }
            buf = p;
        }
        buf[n++] = (char)c;
        prev_us = 0;
        any = 1;
        bump_byte(lx);
    }
    if (prev_us) {
        /* Trailing underscore, or underscore with no digits. */
        *bad = 1;
    }
    if (!any) {
        *bad = 1;
    }
    buf[n] = '\0';
    *digits = buf;
    *nd = n;
    return any;
}

static int is_bin(unsigned char c) {
    return c == '0' || c == '1';
}

static int is_dec(unsigned char c) {
    return is_digit(c);
}

static int is_hex(unsigned char c) {
    return hex_val(c) >= 0;
}

static void lex_number(lexer *lx) {
    uint32_t line = lx->line;
    uint32_t col = lx->col;
    size_t begin = lx->i;
    int base = 10;
    int bad = 0;
    int is_float = 0;
    int saw_us = 0;
    char *digits = NULL;
    size_t nd = 0;
    yy_token t;
    size_t mark;

    if (at(lx, lx->i) == '0' && (at(lx, lx->i + 1) == 'x' || at(lx, lx->i + 1) == 'X')) {
        base = 16;
        bump_byte(lx);
        bump_byte(lx);
        take_underscored_digits(lx, is_hex, &digits, &nd, &bad);
    } else if (at(lx, lx->i) == '0' &&
               (at(lx, lx->i + 1) == 'b' || at(lx, lx->i + 1) == 'B')) {
        base = 2;
        bump_byte(lx);
        bump_byte(lx);
        take_underscored_digits(lx, is_bin, &digits, &nd, &bad);
    } else {
        mark = lx->i;
        take_underscored_digits(lx, is_dec, &digits, &nd, &bad);
        /* Detect underscores by comparing consumed span to digit count + nothing.
           Simpler: rescan is unnecessary; bad already flags doubled underscores.
           Floats cannot contain underscores. Remember if any '_' was consumed. */
        {
            size_t k;
            for (k = mark; k < lx->i; k++) {
                if (lx->src[k] == '_') {
                    saw_us = 1;
                }
            }
        }
        /* Float: decimal point followed by a digit, or an exponent. */
        if (at(lx, lx->i) == '.' && is_digit(at(lx, lx->i + 1))) {
            is_float = 1;
        } else if (at(lx, lx->i) == 'e' || at(lx, lx->i) == 'E') {
            is_float = 1;
        }
    }

    if (is_float) {
        /* Rebuild the lexeme from the source, then continue the float tail.
           Underscores are illegal in floats (the integer rule does not extend). */
        size_t frac_begin;
        if (saw_us || bad) {
            lex_error(lx, line, col, "underscore is not allowed in a float literal");
            bad = 1;
        }
        if (at(lx, lx->i) == '.' && is_digit(at(lx, lx->i + 1))) {
            bump_byte(lx); /* dot */
            frac_begin = lx->i;
            while (is_digit(at(lx, lx->i))) {
                bump_byte(lx);
            }
            if (lx->i == frac_begin) {
                bad = 1;
            }
        }
        if (at(lx, lx->i) == 'e' || at(lx, lx->i) == 'E') {
            bump_byte(lx);
            if (at(lx, lx->i) == '+' || at(lx, lx->i) == '-') {
                bump_byte(lx);
            }
            if (!is_digit(at(lx, lx->i))) {
                lex_error(lx, line, col, "float exponent has no digits");
                bad = 1;
            }
            while (is_digit(at(lx, lx->i))) {
                bump_byte(lx);
            }
        }
        t = bare(lx, bad ? YY_ERROR : YY_FLOAT, line, col, begin);
        if (!bad) {
            int suffix = 0;
            if ((at(lx, lx->i) == 'f' || at(lx, lx->i) == 'F') &&
                at(lx, lx->i + 1) == '3' && at(lx, lx->i + 2) == '2') {
                suffix = 32;
                bump_byte(lx);
                bump_byte(lx);
                bump_byte(lx);
            } else if ((at(lx, lx->i) == 'f' || at(lx, lx->i) == 'F') &&
                       at(lx, lx->i + 1) == '6' && at(lx, lx->i + 2) == '4') {
                suffix = 64;
                bump_byte(lx);
                bump_byte(lx);
                bump_byte(lx);
            } else if (is_ident_start(at(lx, lx->i))) {
                lex_error(lx, line, col, "invalid suffix on float literal");
                t.kind = YY_ERROR;
            }
            t.length = (uint32_t)(lx->i - begin);
            t.aux = suffix;
            t.text = yy_arena_str(lx->arena, lx->src + begin, t.length);
            t.text_len = t.length;
        }
        free(digits);
        push_tok(lx, t);
        return;
    }

    if (bad || !digits || nd == 0) {
        lex_error(lx, line, col, "invalid numeric literal");
        /* Consume a glued identifier tail so `0x` does not become ident. */
        while (is_ident_cont(at(lx, lx->i))) {
            bump_byte(lx);
        }
        t = bare(lx, YY_ERROR, line, col, begin);
        free(digits);
        push_tok(lx, t);
        return;
    }
    if (is_ident_start(at(lx, lx->i))) {
        lex_error(lx, line, col, "invalid suffix on integer literal");
        while (is_ident_cont(at(lx, lx->i))) {
            bump_byte(lx);
        }
        t = bare(lx, YY_ERROR, line, col, begin);
        free(digits);
        push_tok(lx, t);
        return;
    }
    t = bare(lx, YY_INT, line, col, begin);
    t.aux = base;
    t.text = yy_arena_str(lx->arena, digits, nd);
    t.text_len = nd;
    free(digits);
    push_tok(lx, t);
}

static void lex_line_comment(lexer *lx) {
    /* `//` already about to be consumed by caller, or consume here. */
    bump_byte(lx);
    bump_byte(lx);
    while (lx->i < lx->len) {
        unsigned char c = at(lx, lx->i);
        if (c == '\n' || c == '\r') {
            break;
        }
        if (c < 0x80) {
            bump_byte(lx);
        } else {
            uint32_t cp;
            decode_utf8(lx, &cp);
        }
    }
}

static void lex_block_comment(lexer *lx) {
    uint32_t line = lx->line;
    uint32_t col = lx->col;
    bump_byte(lx);
    bump_byte(lx);
    while (lx->i < lx->len) {
        if (at(lx, lx->i) == '*' && at(lx, lx->i + 1) == '/') {
            bump_byte(lx);
            bump_byte(lx);
            return;
        }
        if (at(lx, lx->i) < 0x80) {
            bump_byte(lx);
        } else {
            uint32_t cp;
            decode_utf8(lx, &cp);
        }
    }
    lex_error(lx, line, col, "unterminated block comment");
}

static void push_simple(lexer *lx, int kind, uint32_t line, uint32_t col, size_t begin) {
    push_tok(lx, bare(lx, kind, line, col, begin));
}

static void lex_operator_or_punct(lexer *lx) {
    uint32_t line = lx->line;
    uint32_t col = lx->col;
    size_t begin = lx->i;
    unsigned char c = at(lx, lx->i);
    unsigned char n1 = at(lx, lx->i + 1);
    unsigned char n2 = at(lx, lx->i + 2);
    bump_byte(lx);
    switch (c) {
    case '(':
        push_simple(lx, YY_LPAREN, line, col, begin);
        return;
    case ')':
        push_simple(lx, YY_RPAREN, line, col, begin);
        return;
    case '[':
        push_simple(lx, YY_LBRACK, line, col, begin);
        return;
    case ']':
        push_simple(lx, YY_RBRACK, line, col, begin);
        return;
    case '{':
        push_simple(lx, YY_LBRACE, line, col, begin);
        return;
    case '}':
        push_simple(lx, YY_RBRACE, line, col, begin);
        return;
    case ',':
        push_simple(lx, YY_COMMA, line, col, begin);
        return;
    case ';':
        push_simple(lx, YY_SEMI, line, col, begin);
        return;
    case ':':
        push_simple(lx, YY_COLON, line, col, begin);
        return;
    case '.':
        push_simple(lx, YY_DOT, line, col, begin);
        return;
    case '?':
        push_simple(lx, YY_QUESTION, line, col, begin);
        return;
    case '~':
        push_simple(lx, YY_TILDE, line, col, begin);
        return;
    case '+':
        if (n1 == '+') {
            bump_byte(lx);
            lex_error(lx, line, col, "'++' is not valid in y0");
            push_simple(lx, YY_PLUS_PLUS, line, col, begin);
            return;
        }
        if (n1 == '=') {
            bump_byte(lx);
            push_simple(lx, YY_PLUS_EQ, line, col, begin);
            return;
        }
        push_simple(lx, YY_PLUS, line, col, begin);
        return;
    case '-':
        if (n1 == '-') {
            bump_byte(lx);
            lex_error(lx, line, col, "'--' is not valid in y0");
            push_simple(lx, YY_MINUS_MINUS, line, col, begin);
            return;
        }
        if (n1 == '>') {
            bump_byte(lx);
            lex_error(lx, line, col, "'->' is not valid in y0");
            push_simple(lx, YY_ARROW, line, col, begin);
            return;
        }
        if (n1 == '=') {
            bump_byte(lx);
            push_simple(lx, YY_MINUS_EQ, line, col, begin);
            return;
        }
        push_simple(lx, YY_MINUS, line, col, begin);
        return;
    case '*':
        if (n1 == '=') {
            bump_byte(lx);
            push_simple(lx, YY_STAR_EQ, line, col, begin);
            return;
        }
        push_simple(lx, YY_STAR, line, col, begin);
        return;
    case '/':
        if (n1 == '=') {
            bump_byte(lx);
            push_simple(lx, YY_SLASH_EQ, line, col, begin);
            return;
        }
        push_simple(lx, YY_SLASH, line, col, begin);
        return;
    case '%':
        if (n1 == '=') {
            bump_byte(lx);
            push_simple(lx, YY_PERCENT_EQ, line, col, begin);
            return;
        }
        push_simple(lx, YY_PERCENT, line, col, begin);
        return;
    case '!':
        if (n1 == '=') {
            bump_byte(lx);
            push_simple(lx, YY_BANG_EQ, line, col, begin);
            return;
        }
        push_simple(lx, YY_BANG, line, col, begin);
        return;
    case '=':
        if (n1 == '=') {
            bump_byte(lx);
            push_simple(lx, YY_EQ_EQ, line, col, begin);
            return;
        }
        push_simple(lx, YY_EQ, line, col, begin);
        return;
    case '<':
        if (n1 == '<' && n2 == '=') {
            bump_byte(lx);
            bump_byte(lx);
            push_simple(lx, YY_LT_LT_EQ, line, col, begin);
            return;
        }
        if (n1 == '<') {
            bump_byte(lx);
            push_simple(lx, YY_LT_LT, line, col, begin);
            return;
        }
        if (n1 == '=') {
            bump_byte(lx);
            push_simple(lx, YY_LT_EQ, line, col, begin);
            return;
        }
        push_simple(lx, YY_LT, line, col, begin);
        return;
    case '>':
        if (n1 == '>' && n2 == '=') {
            bump_byte(lx);
            bump_byte(lx);
            push_simple(lx, YY_GT_GT_EQ, line, col, begin);
            return;
        }
        if (n1 == '>') {
            bump_byte(lx);
            push_simple(lx, YY_GT_GT, line, col, begin);
            return;
        }
        if (n1 == '=') {
            bump_byte(lx);
            push_simple(lx, YY_GT_EQ, line, col, begin);
            return;
        }
        push_simple(lx, YY_GT, line, col, begin);
        return;
    case '&':
        if (n1 == '&') {
            bump_byte(lx);
            push_simple(lx, YY_AMP_AMP, line, col, begin);
            return;
        }
        if (n1 == '=') {
            bump_byte(lx);
            push_simple(lx, YY_AMP_EQ, line, col, begin);
            return;
        }
        push_simple(lx, YY_AMP, line, col, begin);
        return;
    case '|':
        if (n1 == '|') {
            bump_byte(lx);
            push_simple(lx, YY_PIPE_PIPE, line, col, begin);
            return;
        }
        if (n1 == '=') {
            bump_byte(lx);
            push_simple(lx, YY_PIPE_EQ, line, col, begin);
            return;
        }
        push_simple(lx, YY_PIPE, line, col, begin);
        return;
    case '^':
        if (n1 == '=') {
            bump_byte(lx);
            push_simple(lx, YY_CARET_EQ, line, col, begin);
            return;
        }
        push_simple(lx, YY_CARET, line, col, begin);
        return;
    default: {
        yy_token t = bare(lx, YY_ERROR, line, col, begin);
        lex_error(lx, line, col, "unexpected character U+%04X", c);
        push_simple(lx, t.kind, line, col, begin);
        return;
    }
    }
}

static void consume_newline(lexer *lx) {
    if (at(lx, lx->i) == '\r' && at(lx, lx->i + 1) == '\n') {
        lx->i += 2;
        lx->line++;
        lx->col = 1;
        return;
    }
    if (at(lx, lx->i) == '\r' || at(lx, lx->i) == '\n') {
        lx->i++;
        lx->line++;
        lx->col = 1;
    }
}

void yy_tokenize(yy_arena *a, const char *filename, const char *src, size_t len,
                 yy_lex_out *out) {
    lexer lx;
    memset(&lx, 0, sizeof(lx));
    memset(out, 0, sizeof(*out));
    lx.filename = filename ? filename : "<input>";
    lx.src = src ? src : "";
    lx.len = src ? len : 0;
    lx.line = 1;
    lx.col = 1;
    lx.arena = a;
    lx.err_tail = &lx.err_head;

    if (lx.len >= 3 && (unsigned char)lx.src[0] == 0xEF &&
        (unsigned char)lx.src[1] == 0xBB && (unsigned char)lx.src[2] == 0xBF) {
        lex_error(&lx, 1, 1, "byte order mark is not allowed");
        lx.i = 3;
        lx.col = 2; /* one scalar, then the next column */
    }

    while (lx.i < lx.len) {
        unsigned char c = at(&lx, lx.i);
        if (c == 0) {
            lex_error(&lx, lx.line, lx.col, "NUL byte in source");
            bump_byte(&lx);
            continue;
        }
        if (c == ' ' || c == '\t') {
            bump_byte(&lx);
            continue;
        }
        if (c == '\n' || c == '\r') {
            uint32_t line = lx.line;
            uint32_t col = lx.col;
            size_t begin = lx.i;
            consume_newline(&lx);
            push_simple(&lx, YY_NEWLINE, line, col, begin);
            continue;
        }
        if (c == '/' && at(&lx, lx.i + 1) == '/') {
            lex_line_comment(&lx);
            continue;
        }
        if (c == '/' && at(&lx, lx.i + 1) == '*') {
            lex_block_comment(&lx);
            continue;
        }
        if (is_ident_start(c)) {
            lex_ident(&lx);
            continue;
        }
        if (c == '$') {
            lex_dollar(&lx);
            continue;
        }
        if (is_digit(c)) {
            lex_number(&lx);
            continue;
        }
        if (c == '\'') {
            lex_char(&lx);
            continue;
        }
        if (c == '"') {
            lex_string(&lx);
            continue;
        }
        if (c < 0x80) {
            lex_operator_or_punct(&lx);
            continue;
        }
        {
            uint32_t cp = 0;
            uint32_t line = lx.line;
            uint32_t col = lx.col;
            if (!decode_utf8(&lx, &cp)) {
                continue;
            }
            lex_error(&lx, line, col, "unexpected character U+%04X", cp);
            {
                yy_token t;
                memset(&t, 0, sizeof(t));
                t.kind = YY_ERROR;
                t.line = line;
                t.col = col;
                push_tok(&lx, t);
            }
        }
    }
    {
        yy_token eof;
        memset(&eof, 0, sizeof(eof));
        eof.kind = YY_EOF;
        eof.line = lx.line;
        eof.col = lx.col;
        eof.offset = (uint32_t)lx.i;
        push_tok(&lx, eof);
    }
    out->toks = lx.toks;
    out->count = lx.ntoks;
    out->errors = lx.err_head;
    out->error_count = lx.nerrors;
}

const char *yy_tok_name(int kind) {
    switch (kind) {
    case YY_EOF: return "eof";
    case YY_NEWLINE: return "newline";
    case YY_IDENT: return "ident";
    case YY_PLACE: return "placeholder";
    case YY_DOLLAR: return "dollar";
    case YY_DOLLAR_COUNT: return "dollar-count";
    case YY_INT: return "int";
    case YY_FLOAT: return "float";
    case YY_CHAR: return "char";
    case YY_STRING: return "string";
    case YY_RESERVED: return "reserved";
    case YY_AS: return "as";
    case YY_BOOL_KW: return "bool";
    case YY_BREAK: return "break";
    case YY_CASE: return "case";
    case YY_CHAR_KW: return "char-kw";
    case YY_CLASS: return "class";
    case YY_CONST: return "const";
    case YY_CONTINUE: return "continue";
    case YY_DEFAULT: return "default";
    case YY_ELSE: return "else";
    case YY_F32_KW: return "f32";
    case YY_F64_KW: return "f64";
    case YY_FALSE: return "false";
    case YY_FN: return "fn";
    case YY_FOR: return "for";
    case YY_I128: return "i128";
    case YY_I16: return "i16";
    case YY_I256: return "i256";
    case YY_I32: return "i32";
    case YY_I64: return "i64";
    case YY_I8: return "i8";
    case YY_IF: return "if";
    case YY_IMPORT: return "import";
    case YY_IN: return "in";
    case YY_NEW: return "new";
    case YY_NIL: return "nil";
    case YY_RETURN: return "return";
    case YY_SIZEOF: return "sizeof";
    case YY_STR_KW: return "str";
    case YY_STRUCT: return "struct";
    case YY_SWITCH: return "switch";
    case YY_THIS: return "this";
    case YY_TRUE: return "true";
    case YY_U128: return "u128";
    case YY_U16: return "u16";
    case YY_U256: return "u256";
    case YY_U32: return "u32";
    case YY_U64: return "u64";
    case YY_U8: return "u8";
    case YY_USING: return "using";
    case YY_WHILE: return "while";
    case YY_LPAREN: return "(";
    case YY_RPAREN: return ")";
    case YY_LBRACK: return "[";
    case YY_RBRACK: return "]";
    case YY_LBRACE: return "{";
    case YY_RBRACE: return "}";
    case YY_COMMA: return ",";
    case YY_SEMI: return ";";
    case YY_COLON: return ":";
    case YY_DOT: return ".";
    case YY_QUESTION: return "?";
    case YY_PLUS: return "+";
    case YY_MINUS: return "-";
    case YY_STAR: return "*";
    case YY_SLASH: return "/";
    case YY_PERCENT: return "%";
    case YY_BANG: return "!";
    case YY_TILDE: return "~";
    case YY_AMP: return "&";
    case YY_CARET: return "^";
    case YY_PIPE: return "|";
    case YY_EQ: return "=";
    case YY_LT: return "<";
    case YY_GT: return ">";
    case YY_PLUS_EQ: return "+=";
    case YY_MINUS_EQ: return "-=";
    case YY_STAR_EQ: return "*=";
    case YY_SLASH_EQ: return "/=";
    case YY_PERCENT_EQ: return "%=";
    case YY_AMP_EQ: return "&=";
    case YY_CARET_EQ: return "^=";
    case YY_PIPE_EQ: return "|=";
    case YY_LT_LT: return "<<";
    case YY_GT_GT: return ">>";
    case YY_LT_LT_EQ: return "<<=";
    case YY_GT_GT_EQ: return ">>=";
    case YY_EQ_EQ: return "==";
    case YY_BANG_EQ: return "!=";
    case YY_LT_EQ: return "<=";
    case YY_GT_EQ: return ">=";
    case YY_AMP_AMP: return "&&";
    case YY_PIPE_PIPE: return "||";
    case YY_ARROW: return "->";
    case YY_PLUS_PLUS: return "++";
    case YY_MINUS_MINUS: return "--";
    case YY_ERROR: return "error";
    default: return "?";
    }
}

yy_lex_result *yy_lex(const char *filename, const char *src, size_t len) {
    yy_arena *a = yy_arena_new();
    yy_lex_out out;
    yy_lex_result *r;
    size_t i;
    if (!a) {
        return NULL;
    }
    yy_tokenize(a, filename, src, len, &out);
    r = (yy_lex_result *)calloc(1, sizeof(*r));
    if (!r) {
        free(out.toks);
        yy_arena_free(a);
        return NULL;
    }
    r->arena = a;
    r->errors = out.errors;
    r->error_count = out.error_count;
    r->count = out.count;
    r->toks = (yy_tok_info *)yy_arena_alloc(a, (out.count ? out.count : 1) * sizeof(yy_tok_info), 8);
    if (!r->toks) {
        free(out.toks);
        free(r);
        yy_arena_free(a);
        return NULL;
    }
    for (i = 0; i < out.count; i++) {
        r->toks[i].kind = out.toks[i].kind;
        r->toks[i].line = out.toks[i].line;
        r->toks[i].col = out.toks[i].col;
        r->toks[i].text = out.toks[i].text;
        r->toks[i].text_len = out.toks[i].text_len;
        r->toks[i].uval = out.toks[i].uval;
        r->toks[i].has_uval = out.toks[i].has_uval;
        r->toks[i].aux = out.toks[i].aux;
        if (src && out.toks[i].length) {
            r->toks[i].lexeme = src + out.toks[i].offset;
            r->toks[i].lexeme_len = out.toks[i].length;
        }
    }
    free(out.toks);
    return r;
}

void yy_lex_free(yy_lex_result *r) {
    if (!r) {
        return;
    }
    yy_arena_free((yy_arena *)r->arena);
    free(r);
}
