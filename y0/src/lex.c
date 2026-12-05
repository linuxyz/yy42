#include "lex.h"

#include <string.h>

typedef struct Lex {
    const char *file;
    const unsigned char *s;
    size_t n;
    size_t i;
    int line;
    int col;
    Arena *ar;
    Diag *diag;
    Token *toks;
    int ntok;
    int cap;
} Lex;

static SrcPos here(Lex *L) {
    SrcPos p;
    p.file = L->file;
    p.line = L->line;
    p.col = L->col;
    return p;
}

static int peekc(Lex *L) {
    if (L->i >= L->n) {
        return -1;
    }
    return L->s[L->i];
}

static int peeki(Lex *L, size_t k) {
    if (L->i + k >= L->n) {
        return -1;
    }
    return L->s[L->i + k];
}

static int getc_l(Lex *L) {
    if (L->i >= L->n) {
        return -1;
    }
    int c = L->s[L->i++];
    if (c == '\n') {
        L->line++;
        L->col = 1;
    } else {
        L->col++;
    }
    return c;
}

static void push_tok(Lex *L, Token t) {
    if (L->ntok + 1 >= L->cap) {
        int nc = L->cap ? L->cap * 2 : 128;
        L->toks = yrealloc(L->toks, (size_t)nc * sizeof(Token));
        L->cap = nc;
    }
    L->toks[L->ntok++] = t;
}

static void err_at(Lex *L, SrcPos pos, const char *msg) {
    Token t;
    memset(&t, 0, sizeof t);
    t.kind = TK_BAD;
    t.pos = pos;
    t.msg = arena_strdup(L->ar, msg);
    push_tok(L, t);
    diag_error(L->diag, pos, "%s", msg);
}

static int is_ident_start(int c) {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_';
}

static int is_ident_cont(int c) {
    return is_ident_start(c) || (c >= '0' && c <= '9');
}

static TkKind keyword_or_ident(const char *s, size_t n) {
    static const struct {
        const char *s;
        TkKind k;
        int reserved;
    } tab[] = {
        {"and", TK_RESERVED, 1},   {"as", TK_KW_AS, 0},
        {"async", TK_RESERVED, 1}, {"await", TK_RESERVED, 1},
        {"bool", TK_KW_BOOL, 0},   {"box", TK_RESERVED, 1},
        {"break", TK_KW_BREAK, 0}, {"case", TK_KW_CASE, 0},
        {"char", TK_KW_CHAR, 0},   {"class", TK_KW_CLASS, 0},
        {"const", TK_KW_CONST, 0}, {"continue", TK_KW_CONTINUE, 0},
        {"default", TK_KW_DEFAULT, 0}, {"else", TK_KW_ELSE, 0},
        {"enum", TK_RESERVED, 1},  {"extern", TK_KW_EXTERN, 0},
        {"f32", TK_KW_F32, 0},     {"f64", TK_KW_F64, 0},
        {"false", TK_KW_FALSE, 0}, {"fn", TK_KW_FN, 0},
        {"for", TK_KW_FOR, 0},     {"from", TK_RESERVED, 1},
        {"goto", TK_RESERVED, 1},  {"i128", TK_KW_I128, 0},
        {"i16", TK_KW_I16, 0},     {"i256", TK_KW_I256, 0},
        {"i32", TK_KW_I32, 0},     {"i64", TK_KW_I64, 0},
        {"i8", TK_KW_I8, 0},       {"if", TK_KW_IF, 0},
        {"impl", TK_RESERVED, 1},  {"import", TK_KW_IMPORT, 0},
        {"let", TK_RESERVED, 1},
        {"match", TK_RESERVED, 1}, {"mut", TK_RESERVED, 1},
        {"new", TK_KW_NEW, 0},     {"nil", TK_KW_NIL, 0},
        {"or", TK_RESERVED, 1},    {"pointer", TK_RESERVED, 1},
        {"ptr", TK_RESERVED, 1},   {"pub", TK_RESERVED, 1},
        {"ref", TK_RESERVED, 1},   {"return", TK_KW_RETURN, 0},
        {"self", TK_RESERVED, 1},  {"Self", TK_RESERVED, 1},
        {"sizeof", TK_KW_SIZEOF, 0}, {"str", TK_KW_STR, 0},
        {"struct", TK_KW_STRUCT, 0}, {"switch", TK_KW_SWITCH, 0},
        {"this", TK_KW_THIS, 0},   {"tie", TK_RESERVED, 1},
        {"trait", TK_RESERVED, 1}, {"true", TK_KW_TRUE, 0},
        {"u128", TK_KW_U128, 0},   {"u16", TK_KW_U16, 0},
        {"u256", TK_KW_U256, 0},   {"u32", TK_KW_U32, 0},
        {"u64", TK_KW_U64, 0},     {"u8", TK_KW_U8, 0},
        {"union", TK_RESERVED, 1}, {"using", TK_KW_USING, 0},
        {"var", TK_RESERVED, 1},   {"void", TK_RESERVED, 1},
        {"where", TK_RESERVED, 1}, {"while", TK_KW_WHILE, 0},
        {"yield", TK_RESERVED, 1},
    };
    for (size_t i = 0; i < sizeof tab / sizeof tab[0]; i++) {
        size_t ln = strlen(tab[i].s);
        if (ln == n && memcmp(tab[i].s, s, n) == 0) {
            return tab[i].k;
        }
    }
    return TK_IDENT;
}

static int hex_val(int c) {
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

static int append_cp(unsigned char **buf, size_t *len, size_t *cap, uint32_t cp) {
    unsigned char tmp[4];
    int n = utf8_encode(cp, tmp);
    if (n < 0) {
        return -1;
    }
    if (*len + (size_t)n + 1 > *cap) {
        size_t nc = *cap ? *cap * 2 : 32;
        while (nc < *len + (size_t)n + 1) {
            nc *= 2;
        }
        *buf = yrealloc(*buf, nc);
        *cap = nc;
    }
    memcpy(*buf + *len, tmp, (size_t)n);
    *len += (size_t)n;
    (*buf)[*len] = 0;
    return 0;
}

/* Read an escape. Source cursor is just after the backslash. Returns 0 and sets *cp,
   or -1. Empty-char is not an escape. cp may be 0 for \0. */
static int read_escape(Lex *L, uint32_t *cp) {
    int c = getc_l(L);
    if (c < 0) {
        return -1;
    }
    switch (c) {
    case 'n':
        *cp = '\n';
        return 0;
    case 'r':
        *cp = '\r';
        return 0;
    case 't':
        *cp = '\t';
        return 0;
    case '\\':
        *cp = '\\';
        return 0;
    case '\'':
        *cp = '\'';
        return 0;
    case '"':
        *cp = '"';
        return 0;
    case '0':
        *cp = 0;
        return 0;
    case 'u':
        if (getc_l(L) != '{') {
            return -1;
        }
        {
            uint32_t v = 0;
            int nd = 0;
            for (;;) {
                int h = peekc(L);
                if (h == '}') {
                    break;
                }
                int d = hex_val(h);
                if (d < 0 || nd >= 6) {
                    return -1;
                }
                v = (v << 4) | (uint32_t)d;
                getc_l(L);
                nd++;
            }
            if (nd == 0 || getc_l(L) != '}') {
                return -1;
            }
            if (v > 0x10FFFF || (v >= 0xD800 && v <= 0xDFFF)) {
                return -1;
            }
            *cp = v;
            return 0;
        }
    default:
        return -1;
    }
}

static void lex_string(Lex *L, SrcPos start, int quote) {
    unsigned char *buf = NULL;
    size_t len = 0, cap = 0;
    int cps = 0;
    int bad = 0;
    uint32_t only = 0;
    while (peekc(L) >= 0 && peekc(L) != quote) {
        int c = peekc(L);
        if (c == '\n' || c == '\r') {
            bad = 1;
            err_at(L, here(L), "newline in literal");
            break;
        }
        if (c == '\\') {
            getc_l(L);
            uint32_t cp = 0;
            if (read_escape(L, &cp) != 0) {
                bad = 1;
                err_at(L, start, "invalid escape");
                break;
            }
            if (append_cp(&buf, &len, &cap, cp) != 0) {
                bad = 1;
                break;
            }
            only = cp;
            cps++;
            continue;
        }
        size_t adv = 0;
        int cp = utf8_decode(L->s + L->i, L->n - L->i, &adv);
        if (cp < 0) {
            bad = 1;
            err_at(L, here(L), "invalid UTF-8 in literal");
            break;
        }
        for (size_t k = 0; k < adv; k++) {
            getc_l(L);
        }
        if (append_cp(&buf, &len, &cap, (uint32_t)cp) != 0) {
            bad = 1;
            break;
        }
        only = (uint32_t)cp;
        cps++;
    }
    if (!bad && peekc(L) != quote) {
        bad = 1;
        err_at(L, start, "unterminated literal");
    } else if (peekc(L) == quote) {
        getc_l(L);
    }
    if (bad) {
        yfree(buf);
        return;
    }
    if (quote == '\'') {
        Token t;
        memset(&t, 0, sizeof t);
        t.kind = TK_CHAR;
        t.pos = start;
        if (cps == 0) {
            t.ch = -1;
        } else if (cps == 1) {
            t.ch = (int32_t)only;
        } else {
            yfree(buf);
            err_at(L, start, "character literal must be one scalar or empty");
            return;
        }
        push_tok(L, t);
        yfree(buf);
        return;
    }
    Token t;
    memset(&t, 0, sizeof t);
    t.kind = TK_STR;
    t.pos = start;
    t.len = len;
    t.text = arena_strndup(L->ar, buf ? (char *)buf : "", len);
    push_tok(L, t);
    yfree(buf);
}

static int is_digit_base(int c, int base) {
    int d = hex_val(c);
    return d >= 0 && d < base;
}

static void lex_number(Lex *L, SrcPos start) {
    int base = 10;
    size_t digs_at = L->i;
    if (peekc(L) == '0' && (peeki(L, 1) == 'x' || peeki(L, 1) == 'b')) {
        base = peeki(L, 1) == 'x' ? 16 : 2;
        getc_l(L);
        getc_l(L);
        digs_at = L->i;
    }
    char *raw = NULL;
    size_t rn = 0, rc = 0;
    int any = 0;
    int bad = 0;
    int prev_us = 1;
    while (peekc(L) == '_' || is_digit_base(peekc(L), base)) {
        int c = getc_l(L);
        if (c == '_') {
            if (prev_us) {
                bad = 1;
            }
            prev_us = 1;
            continue;
        }
        prev_us = 0;
        any = 1;
        if (rn + 2 > rc) {
            rc = rc ? rc * 2 : 32;
            raw = yrealloc(raw, rc);
        }
        raw[rn++] = (char)c;
    }
    if (prev_us && any) {
        bad = 1;
    }
    if (!any) {
        bad = 1;
    }
    int is_float = 0;
    if (base == 10 && peekc(L) == '.') {
        int n1 = peeki(L, 1);
        if (is_digit_base(n1, 10) || n1 == 'e' || n1 == 'E') {
            is_float = 1;
            getc_l(L);
            if (rn + 2 > rc) {
                rc = rc ? rc * 2 : 32;
                raw = yrealloc(raw, rc);
            }
            raw[rn++] = '.';
            int pus = 0;
            while (is_digit_base(peekc(L), 10)) {
                int c = getc_l(L);
                if (rn + 2 > rc) {
                    rc = rc ? rc * 2 : 64;
                    raw = yrealloc(raw, rc);
                }
                raw[rn++] = (char)c;
                pus = 1;
                (void)pus;
            }
        }
    }
    if (base == 10 && (peekc(L) == 'e' || peekc(L) == 'E')) {
        is_float = 1;
        if (rn + 2 > rc) {
            rc = rc ? rc * 2 : 32;
            raw = yrealloc(raw, rc);
        }
        raw[rn++] = (char)getc_l(L);
        if (peekc(L) == '+' || peekc(L) == '-') {
            if (rn + 2 > rc) {
                rc = rc ? rc * 2 : 32;
                raw = yrealloc(raw, rc);
            }
            raw[rn++] = (char)getc_l(L);
        }
        int ed = 0;
        while (is_digit_base(peekc(L), 10)) {
            if (rn + 2 > rc) {
                rc = rc ? rc * 2 : 64;
                raw = yrealloc(raw, rc);
            }
            raw[rn++] = (char)getc_l(L);
            ed++;
        }
        if (ed == 0) {
            bad = 1;
        }
    }
    int suf32 = 0, suf64 = 0;
    if (peekc(L) == 'f' && peeki(L, 1) == '3' && peeki(L, 2) == '2') {
        suf32 = 1;
        getc_l(L);
        getc_l(L);
        getc_l(L);
    } else if (peekc(L) == 'f' && peeki(L, 1) == '6' && peeki(L, 2) == '4') {
        suf64 = 1;
        getc_l(L);
        getc_l(L);
        getc_l(L);
    }
    if (is_ident_start(peekc(L))) {
        bad = 1;
    }
    if (suf32 || suf64) {
        if (!is_float) {
            bad = 1;
        }
    }
    if (bad) {
        yfree(raw);
        err_at(L, start, "invalid numeric literal");
        (void)digs_at;
        return;
    }
    raw[rn] = 0;
    Token t;
    memset(&t, 0, sizeof t);
    t.pos = start;
    t.text = arena_strndup(L->ar, raw, rn);
    t.len = rn;
    yfree(raw);
    if (is_float) {
        t.kind = TK_FLOAT;
        t.f32 = suf32;
        t.f64 = suf64;
    } else {
        t.kind = TK_INT;
        t.base = base;
    }
    push_tok(L, t);
}

static void lex_dollar(Lex *L, SrcPos start) {
    getc_l(L); /* $ */
    if (peekc(L) == '#') {
        getc_l(L);
        Token t;
        memset(&t, 0, sizeof t);
        t.kind = TK_DOLLAR;
        t.pos = start;
        t.dollar_count = true;
        push_tok(L, t);
        return;
    }
    if (peekc(L) == '*') {
        getc_l(L);
        err_at(L, start, "$* is not a token");
        return;
    }
    if (peekc(L) < '0' || peekc(L) > '9') {
        err_at(L, start, "expected a number after $");
        return;
    }
    if (peekc(L) == '0' && peeki(L, 1) >= '0' && peeki(L, 1) <= '9') {
        while (peekc(L) >= '0' && peekc(L) <= '9') {
            getc_l(L);
        }
        err_at(L, start, "leading zero in $n");
        return;
    }
    uint64_t v = 0;
    int big = 0;
    while (peekc(L) >= '0' && peekc(L) <= '9') {
        int d = getc_l(L) - '0';
        if (v > (UINT64_MAX - (uint64_t)d) / 10ULL) {
            big = 1;
        } else {
            v = v * 10ULL + (uint64_t)d;
        }
    }
    Token t;
    memset(&t, 0, sizeof t);
    t.kind = TK_DOLLAR;
    t.pos = start;
    t.dollar_big = big;
    t.dollar_u = v;
    push_tok(L, t);
}

static int starts_op3(Lex *L, const char *s) {
    return peeki(L, 0) == (unsigned char)s[0] && peeki(L, 1) == (unsigned char)s[1] &&
           peeki(L, 2) == (unsigned char)s[2];
}

static void emit_simple(Lex *L, TkKind k, SrcPos pos, int nchar) {
    for (int i = 0; i < nchar; i++) {
        getc_l(L);
    }
    Token t;
    memset(&t, 0, sizeof t);
    t.kind = k;
    t.pos = pos;
    push_tok(L, t);
}

int lex_source(const char *file, const char *src, size_t n, Arena *ar, Diag *diag, TokBuf *out) {
    Lex L;
    memset(&L, 0, sizeof L);
    L.file = file;
    L.s = (const unsigned char *)src;
    L.n = n;
    L.line = 1;
    L.col = 1;
    L.ar = ar;
    L.diag = diag;
    /* A UTF-8 BOM is not a source character. Decoding normally strips it. */
    if (n >= 3 && (unsigned char)src[0] == 0xEF && (unsigned char)src[1] == 0xBB &&
        (unsigned char)src[2] == 0xBF) {
        L.i = 3;
    }
    while (L.i < L.n) {
        int c = peekc(&L);
        SrcPos pos = here(&L);
        if (c == ' ' || c == '\t') {
            getc_l(&L);
            continue;
        }
        if (c == '\r') {
            getc_l(&L);
            if (peekc(&L) == '\n') {
                getc_l(&L);
            }
            Token t;
            memset(&t, 0, sizeof t);
            t.kind = TK_NL;
            t.pos = pos;
            push_tok(&L, t);
            continue;
        }
        if (c == '\n') {
            getc_l(&L);
            Token t;
            memset(&t, 0, sizeof t);
            t.kind = TK_NL;
            t.pos = pos;
            push_tok(&L, t);
            continue;
        }
        if (c == '#') {
            /* $# is consumed in lex_dollar before this. A # comment is only ^[ \t]*#. */
            size_t k = L.i;
            int only_sp = 1;
            while (k > 0) {
                unsigned char p = L.s[k - 1];
                if (p == '\n' || p == '\r') {
                    break;
                }
                if (p != ' ' && p != '\t') {
                    only_sp = 0;
                    break;
                }
                k--;
            }
            if (only_sp) {
                getc_l(&L);
                while (peekc(&L) >= 0 && peekc(&L) != '\n' && peekc(&L) != '\r') {
                    getc_l(&L);
                }
                continue;
            }
        }
        if (c == '/' && peeki(&L, 1) == '/') {
            getc_l(&L);
            getc_l(&L);
            while (peekc(&L) >= 0 && peekc(&L) != '\n' && peekc(&L) != '\r') {
                getc_l(&L);
            }
            continue;
        }
        if (c == '/' && peeki(&L, 1) == '*') {
            getc_l(&L);
            getc_l(&L);
            int closed = 0;
            while (peekc(&L) >= 0) {
                if (peekc(&L) == '*' && peeki(&L, 1) == '/') {
                    getc_l(&L);
                    getc_l(&L);
                    closed = 1;
                    break;
                }
                getc_l(&L);
            }
            if (!closed) {
                err_at(&L, pos, "unterminated block comment");
            }
            continue;
        }
        if (c >= 128) {
            size_t adv = 0;
            int cp = utf8_decode(L.s + L.i, L.n - L.i, &adv);
            if (cp < 0) {
                err_at(&L, pos, "invalid UTF-8");
                getc_l(&L);
            } else {
                err_at(&L, pos, "non-ASCII identifier is not supported");
                for (size_t k = 0; k < adv; k++) {
                    getc_l(&L);
                }
            }
            continue;
        }
        if (is_ident_start(c)) {
            size_t begin = L.i;
            getc_l(&L);
            while (is_ident_cont(peekc(&L))) {
                getc_l(&L);
            }
            size_t len = L.i - begin;
            const char *text = arena_strndup(L.ar, src + begin, len);
            TkKind k = keyword_or_ident(text, len);
            Token t;
            memset(&t, 0, sizeof t);
            t.kind = k;
            t.pos = pos;
            t.text = text;
            t.len = len;
            if (k == TK_IDENT && len == 1 && text[0] == '_') {
                /* Single underscore is a placeholder, still an identifier token.
                   The parser treats a one-character "_" specially. */
            }
            if (k == TK_RESERVED) {
                diag_error(diag, pos, "reserved word '%s'", text);
                t.kind = TK_BAD;
                t.msg = "reserved word";
            }
            push_tok(&L, t);
            continue;
        }
        if (c >= '0' && c <= '9') {
            lex_number(&L, pos);
            continue;
        }
        if (c == '"' || c == '\'') {
            getc_l(&L);
            lex_string(&L, pos, c);
            continue;
        }
        if (c == '$') {
            lex_dollar(&L, pos);
            continue;
        }
        if (starts_op3(&L, "<<=") ) {
            emit_simple(&L, TK_SHL_EQ, pos, 3);
            continue;
        }
        if (starts_op3(&L, ">>=")) {
            emit_simple(&L, TK_SHR_EQ, pos, 3);
            continue;
        }
        if (starts_op3(&L, "++") || (peekc(&L) == '+' && peeki(&L, 1) == '+')) {
            err_at(&L, pos, "++ is not an operator");
            getc_l(&L);
            getc_l(&L);
            continue;
        }
        if (peekc(&L) == '-' && peeki(&L, 1) == '-') {
            err_at(&L, pos, "-- is not an operator");
            getc_l(&L);
            getc_l(&L);
            continue;
        }
        if (peekc(&L) == '-' && peeki(&L, 1) == '>') {
            err_at(&L, pos, "-> is not an operator");
            getc_l(&L);
            getc_l(&L);
            continue;
        }
        /* two-char ops */
        {
            int c1 = peeki(&L, 1);
            TkKind k = TK_BAD;
            if (c == '+' && c1 == '=') k = TK_PLUS_EQ;
            else if (c == '-' && c1 == '=') k = TK_MINUS_EQ;
            else if (c == '*' && c1 == '=') k = TK_STAR_EQ;
            else if (c == '/' && c1 == '=') k = TK_SLASH_EQ;
            else if (c == '%' && c1 == '=') k = TK_PERCENT_EQ;
            else if (c == '&' && c1 == '=') k = TK_AMP_EQ;
            else if (c == '|' && c1 == '=') k = TK_PIPE_EQ;
            else if (c == '^' && c1 == '=') k = TK_CARET_EQ;
            else if (c == '=' && c1 == '=') k = TK_EQEQ;
            else if (c == '!' && c1 == '=') k = TK_NE;
            else if (c == '<' && c1 == '=') k = TK_LE;
            else if (c == '>' && c1 == '=') k = TK_GE;
            else if (c == '&' && c1 == '&') k = TK_AND;
            else if (c == '|' && c1 == '|') k = TK_OR;
            else if (c == '<' && c1 == '<') k = TK_SHL;
            else if (c == '>' && c1 == '>') k = TK_SHR;
            if (k != TK_BAD) {
                emit_simple(&L, k, pos, 2);
                continue;
            }
        }
        {
            TkKind k = TK_BAD;
            switch (c) {
            case '(': k = TK_LPAREN; break;
            case ')': k = TK_RPAREN; break;
            case '[': k = TK_LBRACK; break;
            case ']': k = TK_RBRACK; break;
            case '{': k = TK_LBRACE; break;
            case '}': k = TK_RBRACE; break;
            case ',': k = TK_COMMA; break;
            case ';': k = TK_SEMI; break;
            case ':': k = TK_COLON; break;
            case '.': k = TK_DOT; break;
            case '?': k = TK_QMARK; break;
            case '+': k = TK_PLUS; break;
            case '-': k = TK_MINUS; break;
            case '*': k = TK_STAR; break;
            case '/': k = TK_SLASH; break;
            case '%': k = TK_PERCENT; break;
            case '!': k = TK_BANG; break;
            case '~': k = TK_TILDE; break;
            case '&': k = TK_AMP; break;
            case '|': k = TK_PIPE; break;
            case '^': k = TK_CARET; break;
            case '=': k = TK_EQ; break;
            case '<': k = TK_LT; break;
            case '>': k = TK_GT; break;
            default: break;
            }
            if (k != TK_BAD) {
                emit_simple(&L, k, pos, 1);
                continue;
            }
        }
        err_at(&L, pos, "invalid character");
        getc_l(&L);
    }
    Token eof;
    memset(&eof, 0, sizeof eof);
    eof.kind = TK_EOF;
    eof.pos = here(&L);
    push_tok(&L, eof);
    out->toks = L.toks;
    out->n = L.ntok;
    return diag->nerror ? -1 : 0;
}

void tokbuf_free(TokBuf *b) {
    yfree(b->toks);
    b->toks = NULL;
    b->n = 0;
}

const char *tk_name(TkKind k) {
    switch (k) {
    case TK_EOF: return "eof";
    case TK_NL: return "newline";
    case TK_IDENT: return "identifier";
    case TK_INT: return "integer";
    case TK_FLOAT: return "float";
    case TK_STR: return "string";
    case TK_CHAR: return "char";
    case TK_DOLLAR: return "$";
    default: return "token";
    }
}
