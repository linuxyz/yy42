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
    YTokenList *tokens = &y->tokens;
    if (tokens->size == tokens->capacity) {
        size_t capacity = tokens->capacity ? tokens->capacity * 2 : 128;
        if (capacity < tokens->capacity || capacity > SIZE_MAX / sizeof(*tokens->data))
            y_fail(y, loc, "token capacity overflow");
        YToken *data = y_alloc(y, capacity * sizeof(*data));
        if (tokens->size)
            memcpy(data, tokens->data, tokens->size * sizeof(*data));
        y1_free(y_runtime(y), tokens->data);
        tokens->data = data;
        tokens->capacity = capacity;
    }
    tokens->data[tokens->size++] = (YToken){kind, text, loc};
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
        y1_free(y_runtime(y), s);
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
    y1_free(y_runtime(y), s);
    return v;
}
typedef struct {
    Y *y;
    YText source;
    YLoc loc;
    size_t at;
} LexCursor;

static uint32_t source_scalar(LexCursor *cursor, size_t *at) {
    const unsigned char first = (unsigned char)cursor->source.data[*at];
    if (first < 128) {
        ++*at;
        return first;
    }
    return y_decode(cursor->y, cursor->source, at, cursor->loc);
}

static uint32_t look(LexCursor *cursor, size_t ahead) {
    size_t at = cursor->at;
    uint32_t scalar = UINT32_MAX;
    while (at < cursor->source.size) {
        scalar = source_scalar(cursor, &at);
        if (!ahead--)
            return scalar;
    }
    return UINT32_MAX;
}

static uint32_t advance(LexCursor *cursor) {
    uint32_t scalar = source_scalar(cursor, &cursor->at);
    if (scalar == '\r') {
        if (cursor->at < cursor->source.size && cursor->source.data[cursor->at] == '\n')
            ++cursor->at;
        scalar = '\n';
    }
    if (scalar == '\n') {
        ++cursor->loc.line;
        cursor->loc.column = 1;
    } else {
        ++cursor->loc.column;
    }
    return scalar;
}

static YText utf16_source(Y *y, YText bytes, YLoc loc) {
    if (bytes.size % 2)
        y_fail(y, loc, "invalid UTF-16 length");
    bool little = (unsigned char)bytes.data[0] == 255;
    uint32_t *scalars = y_alloc(y, (bytes.size / 2) * sizeof(*scalars));
    size_t count = 0;
    for (size_t at = 2; at < bytes.size; at += 2) {
        unsigned char a = bytes.data[at], b = bytes.data[at + 1];
        uint32_t scalar = little ? a + 256u * b : 256u * a + b;
        if (scalar >= 0xd800 && scalar <= 0xdbff) {
            if (bytes.size - at < 4)
                y_fail(y, loc, "isolated surrogate");
            at += 2;
            a = bytes.data[at];
            b = bytes.data[at + 1];
            uint32_t low = little ? a + 256u * b : 256u * a + b;
            if (low < 0xdc00 || low > 0xdfff)
                y_fail(y, loc, "isolated surrogate");
            scalar = 0x10000 + ((scalar - 0xd800) << 10) + low - 0xdc00;
        } else if (scalar >= 0xdc00 && scalar <= 0xdfff) {
            y_fail(y, loc, "isolated surrogate");
        }
        scalars[count++] = scalar;
    }
    YText text = y_utf8(y, scalars, count);
    y1_free(y_runtime(y), scalars);
    return text;
}

static uint32_t escape(LexCursor *cursor, YLoc loc) {
    Y *y = cursor->y;
    if (cursor->at == cursor->source.size)
        y_fail(y, loc, "unfinished escape");
    uint32_t scalar = advance(cursor);
    switch (scalar) {
    case 'n': return '\n';
    case 'r': return '\r';
    case 't': return '\t';
    case '0': return 0;
    case '\\': case '\'': case '"': return scalar;
    case 'u': {
        if (look(cursor, 0) != '{')
            y_fail(y, loc, "expected unicode brace");
        advance(cursor);
        uint32_t value = 0;
        unsigned count = 0;
        while (cursor->at < cursor->source.size && look(cursor, 0) != '}') {
            uint32_t digit = advance(cursor);
            int hex = digit >= '0' && digit <= '9' ? (int)(digit - '0') :
                      digit >= 'a' && digit <= 'f' ? (int)(digit - 'a') + 10 :
                      digit >= 'A' && digit <= 'F' ? (int)(digit - 'A') + 10 : -1;
            if (hex < 0 || ++count > 6)
                y_fail(y, loc, "invalid Unicode escape");
            value = value * 16 + (uint32_t)hex;
        }
        if (!count || cursor->at == cursor->source.size || value > 0x10ffff ||
            (value >= 0xd800 && value <= 0xdfff))
            y_fail(y, loc, "invalid Unicode escape");
        advance(cursor);
        return value;
    }
    default: y_fail(y, loc, "unknown escape");
    }
}

static bool raw_end(LexCursor *cursor, const char *tag, size_t length, uint32_t closing_quote) {
    size_t at = cursor->at + 1;
    return length < cursor->source.size - at &&
           !memcmp(cursor->source.data + at, tag, length) &&
           (at += length, source_scalar(cursor, &at) == closing_quote);
}

static const char *operator_text(const char *text, size_t length) {
    static const char *const single[] = {
        "!", "%", "&", "(", ")", "*", "+", ",", "-", ".", "/", ":", ";", "<", "=", ">", "?",
        "[", "]", "^", "{", "|", "}", "~"
    };
    static const char *const pairs[] = {
        "!=", "%=", "&&", "&=", "*=", "+=", "-=", "/=", "<<", "<=", "==", ">=", ">>", "^=", "|=", "||"
    };
    if (length == 3)
        return text[0] == '<' ? "<<=" : ">>=";
    const char *const *table = length == 1 ? single : pairs;
    size_t count = length == 1 ? sizeof(single) / sizeof(*single) : sizeof(pairs) / sizeof(*pairs);
    for (size_t i = 0; i < count; ++i)
        if (!memcmp(table[i], text, length))
            return table[i];
    return NULL;
}

void y_lex(Y *y, YText input, const char *file) {
    y1_free(y_runtime(y), y->lex_source);
    y->lex_source = NULL;
    y->tokens.size = 0;
    y->cursor = 0;
    LexCursor cursor = {.y = y, .source = input, .loc = {file, 1, 1}};
    bool transcoded = input.size >= 2 &&
        (!memcmp(input.data, "\xff\xfe", 2) || !memcmp(input.data, "\xfe\xff", 2));
    if (transcoded) {
        cursor.source = utf16_source(y, input, cursor.loc);
        if (!y->analysis)
            y->lex_source = cursor.source.data;
    } else if (input.size >= 3 && !memcmp(input.data, "\xef\xbb\xbf", 3))
        cursor.source = (YText){input.data + 3, input.size - 3};
    y_analysis_lines(y, file, cursor.source);

    uint32_t *literal = NULL;
    size_t literal_capacity = 0;
    bool only_space = true;
    if (cursor.source.size >= 2 && !memcmp(cursor.source.data, "#!", 2))
        while (cursor.at < cursor.source.size && look(&cursor, 0) != '\n' && look(&cursor, 0) != '\r')
            advance(&cursor);
    while (cursor.at < cursor.source.size) {
        size_t start = cursor.at;
        YLoc loc = cursor.loc;
        uint32_t raw = look(&cursor, 0), c = normalize(raw);
        if (c == ' ' || c == '\t') {
            advance(&cursor);
            continue;
        }
        if (c == '\r' || c == '\n') {
            advance(&cursor);
            only_space = true;
            token(y, YT_NEWLINE, (YText){"\n", 1}, loc, cursor.loc.line, cursor.loc.column);
            continue;
        }
        if ((c == '/' && normalize(look(&cursor, 1)) == '/') || (c == '#' && only_space)) {
            while (cursor.at < cursor.source.size && look(&cursor, 0) != '\n' && look(&cursor, 0) != '\r')
                advance(&cursor);
            continue;
        }
        if (c == '/' && normalize(look(&cursor, 1)) == '*') {
            advance(&cursor);
            advance(&cursor);
            while (cursor.at < cursor.source.size &&
                   !(look(&cursor, 0) == '*' && look(&cursor, 1) == '/'))
                advance(&cursor);
            if (cursor.at == cursor.source.size)
                y_fail(y, loc, "unterminated comment");
            advance(&cursor);
            advance(&cursor);
            continue;
        }
        only_space = false;
        uint32_t following = raw == 'R' ? look(&cursor, 1) : UINT32_MAX;
        bool raw_string = following == '"' || following == 0xff02 || following == 0x201c;
        uint32_t end_quote = closing(raw_string ? following : raw);
        if (end_quote) {
            bool character = !raw_string && (raw == '\'' || raw == 0xff07 || raw == 0x2018);
            if (raw_string)
                advance(&cursor);
            advance(&cursor);
            size_t tag = cursor.at, tag_length = 0;
            if (raw_string) {
                while (cursor.at < cursor.source.size && look(&cursor, 0) != '(') {
                    uint32_t part = advance(&cursor);
                    if (tag_length == 16 || !(part == '_' || (part >= 'a' && part <= 'z') ||
                                               (part >= 'A' && part <= 'Z') || (part >= '0' && part <= '9')))
                        y_fail(y, loc, "invalid raw string tag");
                    ++tag_length;
                }
                if (cursor.at == cursor.source.size)
                    y_fail(y, loc, "unterminated raw string");
                advance(&cursor);
            }
            size_t n = 0;
            bool closed = false;
            while (cursor.at < cursor.source.size) {
                uint32_t next = look(&cursor, 0);
                if (raw_string ? next == ')' && raw_end(&cursor, cursor.source.data + tag, tag_length, end_quote)
                               : next == end_quote) {
                    size_t skip = raw_string ? tag_length + 2 : 1;
                    while (skip--)
                        advance(&cursor);
                    closed = true;
                    break;
                }
                uint32_t value = advance(&cursor);
                if (!raw_string && value == '\n')
                    y_fail(y, loc, "newline in literal");
                if (!raw_string && value == '\\')
                    value = escape(&cursor, loc);
                if (n == literal_capacity) {
                    size_t capacity = literal_capacity ? literal_capacity * 2 : 32;
                    if (capacity < literal_capacity || capacity > SIZE_MAX / sizeof(*literal))
                        y_fail(y, loc, "literal buffer capacity overflow");
                    uint32_t *next_buffer = y_alloc(y, capacity * sizeof(*next_buffer));
                    if (n)
                        memcpy(next_buffer, literal, n * sizeof(*next_buffer));
                    y1_free(y_runtime(y), literal);
                    literal = next_buffer;
                    literal_capacity = capacity;
                }
                literal[n++] = value;
            }
            if (!closed)
                y_fail(y, loc, "unterminated literal");
            if (character && n > 1)
                y_fail(y, loc, "character requires one scalar");
            token(y, character ? YT_CHARACTER : YT_STRING, y_utf8(y, literal, n), loc,
                  cursor.loc.line, cursor.loc.column);
            continue;
        }
        if (raw == 0xff3f) {
            advance(&cursor);
            token(y, YT_WORD, (YText){"_", 1}, loc, cursor.loc.line, cursor.loc.column);
            continue;
        }
        if (letter(raw)) {
            do {
                advance(&cursor);
                raw = look(&cursor, 0);
            } while (letter(raw) || digit(raw));
            YText name = {cursor.source.data + start, cursor.at - start};
            if (name.size > 256)
                y_fail(y, loc, "identifier exceeds 256 bytes");
            token(y, YT_WORD, name, loc, cursor.loc.line, cursor.loc.column);
            continue;
        }
        if (c >= '0' && c <= '9') {
            uint32_t prefix = c == '0' ? look(&cursor, 1) : UINT32_MAX;
            bool hex = prefix == 'x' || prefix == 'X';
            bool binary = prefix == 'b' || prefix == 'B';
            uint32_t previous = advance(&cursor);
            while (cursor.at < cursor.source.size) {
                uint32_t part = look(&cursor, 0);
                bool sign = (part == '+' || part == '-') &&
                    (hex ? previous == 'p' || previous == 'P' :
                     !binary && (previous == 'e' || previous == 'E'));
                if (!((part >= '0' && part <= '9') || (part >= 'a' && part <= 'z') ||
                      (part >= 'A' && part <= 'Z') || part == '_' || part == '.' || sign))
                    break;
                previous = advance(&cursor);
            }
            token(y, YT_NUMBER, (YText){cursor.source.data + start, cursor.at - start}, loc,
                  cursor.loc.line, cursor.loc.column);
            continue;
        }
        if (c == '$') {
            advance(&cursor);
            size_t parameter = cursor.at;
            if (normalize(look(&cursor, 0)) == '#') {
                advance(&cursor);
                token(y, YT_WORD, (YText){"$#", 2}, loc, cursor.loc.line, cursor.loc.column);
                continue;
            }
            uint32_t first = look(&cursor, 0);
            while (look(&cursor, 0) >= '0' && look(&cursor, 0) <= '9')
                advance(&cursor);
            if (cursor.at == parameter || (first == '0' && cursor.at - parameter > 1))
                y_fail(y, loc, "invalid parameter token");
            YText name = {cursor.source.data + start, cursor.at - start};
            if (raw != '$') {
                name = (YText){y_alloc(y, cursor.at - parameter + 2), cursor.at - parameter + 1};
                name.data[0] = '$';
                memcpy(name.data + 1, cursor.source.data + parameter, name.size - 1);
            }
            token(y, YT_WORD, name, loc, cursor.loc.line, cursor.loc.column);
            continue;
        }
        uint32_t second = normalize(look(&cursor, 1));
        if ((c == '+' && second == '+') || (c == '-' && (second == '-' || second == '>')))
            y_fail(y, loc, "unsupported operator");
        if (c == 0 || c >= 128 || !strchr("()[]{}.,;:+-*/%&|^~!?=<>", (int)c))
            y_fail(y, loc, "invalid token");
        char op[3] = {(char)c};
        size_t n = 1;
        if ((second == '=' && strchr("+-*/%&|^=!<>", (int)c)) ||
            (c == second && strchr("&|<>", (int)c))) {
            op[n++] = (char)second;
            if ((c == '<' || c == '>') && c == second && normalize(look(&cursor, 2)) == '=')
                op[n++] = '=';
        }
        const char *text = operator_text(op, n);
        for (size_t i = 0; i < n; ++i)
            advance(&cursor);
        token(y, YT_SYMBOL, (YText){(char *)text, n}, loc, cursor.loc.line, cursor.loc.column);
    }
    token(y, YT_END, (YText){"<eof>", 5}, cursor.loc, cursor.loc.line, cursor.loc.column);
    y1_free(y_runtime(y), literal);
}
