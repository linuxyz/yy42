#include "yy42.h"
#include "analysis.h"
#include <string.h>
#include <stdlib.h>
#include <math.h>
#include <ctype.h>
typedef struct {
    uint32_t first, last;
} YRange;
#include "unicode.inc"
static bool range(uint32_t c, const YRange *r, size_t n) {
    size_t a = 0, b = n;
    while (a < b) {
        size_t m = (a + b) / 2;
        if (c < r[m].first)
            b = m;
        else if (c > r[m].last)
            a = m + 1;
        else
            return true;
    }
    return false;
}
static bool letter(uint32_t c) {
    return c == '_' || range(c, letters, sizeof(letters) / sizeof(*letters));
}
static bool digit(uint32_t c) {
    return range(c, digits, sizeof(digits) / sizeof(*digits));
}
static uint32_t normalize(uint32_t c) {
    if (c == 0x3010)
        return '[';
    if (c == 0x3011)
        return ']';
    if (c >= 0xff01 && c <= 0xff5e) {
        uint32_t a = c - 0xfee0;
        if (a == '_' ||
            !((a >= 'a' && a <= 'z') || (a >= 'A' && a <= 'Z') || (a >= '0' && a <= '9')))
            return a;
    }
    return c;
}
static uint32_t closing(uint32_t c) {
    if (c == '"' || c == '\'' || c == 0xff02 || c == 0xff07)
        return c;
    if (c == 0x201c)
        return 0x201d;
    if (c == 0x2018)
        return 0x2019;
    return 0;
}
static void token(Y *y, YTokenKind kind, YText text, YLoc loc, int line, int column) {
    YToken *t = y_alloc(y, sizeof(*t));
    *t = (YToken){kind, text, loc};
    y_push(y, &y->tokens, t);
    if (y->analysis) y_analysis_token(y, loc, line, column);
}
static bool ascii_digit(char c, bool hex, bool bin) {
    return (c >= '0' && c <= (bin ? '1' : '9')) ||
           (hex && ((c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F')));
}
YValue y_number(Y *y, YToken token) {
    char *s = y_string(y, token.text.data, token.text.size);
    size_t n = token.text.size;
    bool hex = n > 2 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X'),
         bin = n > 2 && s[0] == '0' && (s[1] == 'b' || s[1] == 'B');
    size_t exp = n;
    for (size_t i = 0; i < n; ++i)
        if (hex ? (s[i] == 'p' || s[i] == 'P') : (!bin && (s[i] == 'e' || s[i] == 'E'))) {
            exp = i;
            break;
        }
    for (size_t i = 0; i < n; ++i)
        if (s[i] == '_') {
            bool before = i && (i > exp ? (s[i - 1] >= '0' && s[i - 1] <= '9')
                                        : ascii_digit(s[i - 1], hex, bin));
            bool after = i + 1 < n && (i > exp ? (s[i + 1] >= '0' && s[i + 1] <= '9')
                                               : ascii_digit(s[i + 1], hex, bin));
            if (!before || !after)
                y_fail(y, token.loc, "invalid numeric separator");
        }
    size_t z = 0;
    for (size_t i = 0; i < n; ++i)
        if (s[i] != '_')
            s[z++] = s[i];
    s[z] = 0;
    n = z;
    const char *suffix = NULL;
    for (size_t i = 0; i < y->types.size; ++i) {
        YType *t = y->types.data[i];
        size_t k = strlen(t->name);
        if (t->kind == Y_INT && n > k && !strcmp(s + n - k, t->name)) {
            suffix = t->name;
            s[n - k] = 0;
            n -= k;
            break;
        }
    }
    bool floating = !bin && (hex ? (strchr(s, 'p') || strchr(s, 'P'))
                                 : (strpbrk(s, ".eE") || n > 3 && (!strcmp(s + n - 3, "f32") ||
                                                                   !strcmp(s + n - 3, "f64"))));
    YValue v = {0};
    if (floating) {
        if (suffix)
            y_fail(y, token.loc, "integer suffix on float");
        const char *name = "f64";
        if (n > 3 && (!strcmp(s + n - 3, "f32") || !strcmp(s + n - 3, "f64"))) {
            name = !strcmp(s + n - 3, "f32") ? "f32" : "f64";
            s[n - 3] = 0;
            n -= 3;
        }
        if (hex && !ascii_digit(s[2], true, false))
            y_fail(y, token.loc, "hex float requires leading digit");
        v.type = y_type(y, name);
        char *end;
        v.real = v.type->bits == 32 ? (double)strtof(s, &end) : strtod(s, &end);
        if (end != s + n || !isfinite(v.real))
            y_fail(y, token.loc, "invalid or overflowing float");
        return v;
    }
    v.integer = y_int_parse(y, (YText){s, n}, token.loc);
    if (suffix)
        v.type = y_type(y, suffix);
    else {
        for (int b = 32; b <= 256; b *= 2)
            if (y_int_fits(v.integer, b, true)) {
                char name[32];
                snprintf(name, sizeof(name), "i%d", b);
                v.type = y_type(y, name);
                break;
            }
    }
    if (!v.type || !y_int_fits(v.integer, v.type->bits, v.type->sign))
        y_fail(y, token.loc, "integer literal outside type range");
    return v;
}
void y_lex(Y *y, YText input, const char *file) {
    y->tokens = (YVec){0};
    y->cursor = 0;
    uint32_t *u = y_alloc(y, (input.size + 1) * sizeof(*u));
    size_t count = 0, offset = 0;
    if (input.size >= 3 && !memcmp(input.data, "\xef\xbb\xbf", 3))
        offset = 3;
    if (input.size >= 2 &&
        ((unsigned char)input.data[0] == 255 && (unsigned char)input.data[1] == 254 ||
         (unsigned char)input.data[0] == 254 && (unsigned char)input.data[1] == 255)) {
        bool little = (unsigned char)input.data[0] == 255;
        if (input.size % 2)
            y_fail(y, (YLoc){file, 1, 1}, "invalid UTF-16 length");
        for (offset = 2; offset < input.size; offset += 2) {
            unsigned char a = (unsigned char)input.data[offset],
                          b = (unsigned char)input.data[offset + 1];
            uint32_t c = little ? a + 256u * b : 256u * a + b;
            if (c >= 0xd800 && c <= 0xdbff) {
                offset += 2;
                if (offset >= input.size)
                    y_fail(y, (YLoc){file, 1, 1}, "isolated surrogate");
                a = (unsigned char)input.data[offset];
                b = (unsigned char)input.data[offset + 1];
                uint32_t low = little ? a + 256u * b : 256u * a + b;
                if (low < 0xdc00 || low > 0xdfff)
                    y_fail(y, (YLoc){file, 1, 1}, "isolated surrogate");
                c = 0x10000 + ((c - 0xd800) << 10) + (low - 0xdc00);
            } else if (c >= 0xdc00 && c <= 0xdfff)
                y_fail(y, (YLoc){file, 1, 1}, "isolated surrogate");
            u[count++] = c;
        }
    } else
        while (offset < input.size)
            u[count++] = y_decode(y, input, &offset, (YLoc){file, 1, 1});
    /* Source line endings are normalized once, including raw string contents. */
    size_t z = 0;
    for (size_t i = 0; i < count; ++i) {
        if (u[i] == '\r') {
            if (i + 1 < count && u[i + 1] == '\n')
                ++i;
            u[z++] = '\n';
        } else
            u[z++] = u[i];
    }
    count = z;
    u[count] = 0;
    if (y->analysis) y_analysis_lines(y, file, u, count);
    size_t p = 0;
    int line = 1, column = 1;
    bool only_space = true;
    if (count >= 2 && u[0] == '#' && u[1] == '!')
        while (p < count && u[p] != '\n') {
            ++p;
            ++column;
        }
    while (p < count) {
        YLoc loc = {file, line, column};
        uint32_t c = normalize(u[p]);
        if (c == ' ' || c == '\t') {
            ++p;
            ++column;
            continue;
        }
        if (c == '\n') {
            ++p;
            ++line;
            column = 1;
            only_space = true;
            token(y, YT_NEWLINE, (YText){"\n", 1}, loc, line, column);
            continue;
        }
        if (c == '/' && p + 1 < count && u[p + 1] == '/' || c == '#' && only_space) {
            while (p < count && u[p] != '\n') {
                ++p;
                ++column;
            }
            continue;
        }
        if (c == '/' && p + 1 < count && u[p + 1] == '*') {
            p += 2;
            column += 2;
            bool closed = false;
            while (p < count) {
                if (u[p] == '*' && p + 1 < count && u[p + 1] == '/') {
                    p += 2;
                    column += 2;
                    closed = true;
                    break;
                }
                if (u[p++] == '\n') {
                    ++line;
                    column = 1;
                } else
                    ++column;
            }
            if (!closed)
                y_fail(y, loc, "unterminated comment");
            continue;
        }
        only_space = false;
        bool raw = c == 'R' && p + 1 < count &&
                   (u[p + 1] == '"' || u[p + 1] == 0xff02 || u[p + 1] == 0x201c);
        uint32_t close = closing(raw ? u[p + 1] : u[p]);
        if (close) {
            bool character = !raw && (u[p] == '\'' || u[p] == 0xff07 || u[p] == 0x2018);
            p += raw ? 2 : 1;
            column += raw ? 2 : 1;
            uint32_t tag[16];
            size_t nt = 0;
            if (raw) {
                while (p < count && u[p] != '(') {
                    uint32_t x = u[p++];
                    ++column;
                    if (nt == 16 || !(x == '_' || x >= 'a' && x <= 'z' || x >= 'A' && x <= 'Z' ||
                                      x >= '0' && x <= '9'))
                        y_fail(y, loc, "invalid raw string tag");
                    tag[nt++] = x;
                }
                if (p == count)
                    y_fail(y, loc, "unterminated raw string");
                ++p;
                ++column;
            }
            uint32_t *out = y_alloc(y, (count - p + 1) * sizeof(*out));
            size_t n = 0;
            bool closed = false;
            while (p < count) {
                if (raw) {
                    if (u[p] == ')' && p + nt + 1 < count && u[p + nt + 1] == close &&
                        !memcmp(u + p + 1, tag, nt * sizeof(*tag))) {
                        p += nt + 2;
                        column += (int)nt + 2;
                        closed = true;
                        break;
                    }
                } else if (u[p] == close) {
                    ++p;
                    ++column;
                    closed = true;
                    break;
                }
                uint32_t x = u[p++];
                ++column;
                if (x == '\n') {
                    if (!raw)
                        y_fail(y, loc, "newline in literal");
                    ++line;
                    column = 1;
                }
                if (!raw && x == '\\') {
                    if (p == count)
                        y_fail(y, loc, "unfinished escape");
                    x = u[p++];
                    ++column;
                    switch (x) {
                    case 'n':
                        x = '\n';
                        break;
                    case 'r':
                        x = '\r';
                        break;
                    case 't':
                        x = '\t';
                        break;
                    case '0':
                        x = 0;
                        break;
                    case '\\':
                    case '\'':
                    case '"':
                        break;
                    case 'u': {
                        if (p == count || u[p++] != '{')
                            y_fail(y, loc, "expected unicode brace");
                        ++column;
                        uint32_t value = 0;
                        int digits_n = 0;
                        while (p < count && u[p] != '}') {
                            uint32_t d = u[p++];
                            ++column;
                            int v = d >= '0' && d <= '9'   ? (int)d - '0'
                                    : d >= 'a' && d <= 'f' ? (int)d - 'a' + 10
                                    : d >= 'A' && d <= 'F' ? (int)d - 'A' + 10
                                                           : -1;
                            if (v < 0 || ++digits_n > 6)
                                y_fail(y, loc, "invalid Unicode escape");
                            value = value * 16 + (uint32_t)v;
                        }
                        if (!digits_n || p == count || value > 0x10ffff ||
                            (value >= 0xd800 && value <= 0xdfff))
                            y_fail(y, loc, "invalid Unicode scalar");
                        ++p;
                        ++column;
                        x = value;
                        break;
                    }
                    default:
                        y_fail(y, loc, "unknown escape");
                    }
                }
                out[n++] = x;
            }
            if (!closed)
                y_fail(y, loc, "unterminated literal");
            if (character && n > 1)
                y_fail(y, loc, "character requires one scalar");
            token(y, character ? YT_CHARACTER : YT_STRING, y_utf8(y, out, n), loc, line, column);
            continue;
        }
        if (letter(c)) {
            size_t a = p;
            while (p < count && (letter(normalize(u[p])) || digit(u[p]))) {
                ++p;
                ++column;
            }
            YText name = y_utf8(y, u + a, p - a);
            if (name.size > 256)
                y_fail(y, loc, "identifier exceeds 256 bytes");
            token(y, YT_WORD, name, loc, line, column);
            continue;
        }
        if (c >= '0' && c <= '9') {
            size_t a = p;
            bool hex = p + 1 < count && u[p] == '0' && (u[p + 1] == 'x' || u[p + 1] == 'X');
            while (p < count) {
                uint32_t x = u[p];
                bool sign = p > a && (x == '+' || x == '-') &&
                            (hex ? (u[p - 1] == 'p' || u[p - 1] == 'P')
                                 : (u[p - 1] == 'e' || u[p - 1] == 'E'));
                if (!(x >= '0' && x <= '9' || x >= 'a' && x <= 'z' || x >= 'A' && x <= 'Z' ||
                      x == '_' || x == '.' || sign))
                    break;
                ++p;
                ++column;
            }
            token(y, YT_NUMBER, y_utf8(y, u + a, p - a), loc, line, column);
            continue;
        }
        if (c == '$') {
            size_t a = p++;
            ++column;
            if (p < count && u[p] == '#') {
                ++p;
                ++column;
            } else
                while (p < count && u[p] >= '0' && u[p] <= '9') {
                    ++p;
                    ++column;
                }
            if (p == a + 1)
                y_fail(y, loc, "invalid parameter token");
            token(y, YT_WORD, y_utf8(y, u + a, p - a), loc, line, column);
            continue;
        }
        char op[4] = {0};
        size_t n = 1;
        op[0] = (char)c;
        for (size_t i = 1; i < 3 && p + i < count; ++i)
            if (normalize(u[p + i]) < 128)
                op[i] = (char)normalize(u[p + i]);
        if ((op[0] == '<' || op[0] == '>') && op[1] == op[0] && op[2] == '=')
            n = 3;
        else if ((strchr("+-*/%&|^=!<>", op[0]) && op[1] == '=') ||
                 op[0] == op[1] && strchr("&|<>", op[0]))
            n = 2;
        if (c >= 128 || !strchr("()[]{}.,;:+-*/%&|^~!?=<>", (int)c))
            y_fail(y, loc, "invalid token");
        if ((op[0] == '+' && op[1] == '+') || (op[0] == '-' && (op[1] == '-' || op[1] == '>')))
            y_fail(y, loc, "unsupported operator");
        op[n] = 0;
        token(y, YT_SYMBOL, (YText){y_string(y, op, n), n}, loc, line, column + (int)n);
        p += n;
        column += (int)n;
    }
    token(y, YT_END, (YText){"<eof>", 5}, (YLoc){file, line, column}, line, column);
}
