#include "json.h"
#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void *lsp_resize(void *data, size_t size) {
    void *result = realloc(data, size);
    if (!result) { fputs("y1-lsp: out of memory\n", stderr); exit(1); }
    return result;
}

char *lsp_copy(const char *text, size_t size) {
    char *copy = lsp_resize(NULL, size + 1);
    memcpy(copy, text, size);
    copy[size] = 0;
    return copy;
}

void buffer_add(Buffer *b, const char *text, size_t size) {
    if (size >= SIZE_MAX - b->size) exit(1);
    size_t needed = b->size + size + 1;
    if (needed > b->capacity) {
        size_t doubled = b->capacity <= SIZE_MAX / 2 ? b->capacity * 2 : 0;
        b->capacity = needed > doubled ? needed : doubled;
        b->data = lsp_resize(b->data, b->capacity);
    }
    memcpy(b->data + b->size, text, size);
    b->size += size;
    b->data[b->size] = 0;
}

void buffer_text(Buffer *b, const char *text) { buffer_add(b, text, strlen(text)); }

void buffer_format(Buffer *b, const char *format, ...) {
    char text[128];
    va_list args;
    va_start(args, format);
    int size = vsnprintf(text, sizeof(text), format, args);
    va_end(args);
    if (size < 0 || (size_t)size >= sizeof(text)) exit(1);
    buffer_add(b, text, (size_t)size);
}

void buffer_quote(Buffer *b, const char *text) {
    buffer_text(b, "\"");
    for (const unsigned char *at = (const unsigned char *)text; *at; ++at) {
        if (*at == '"' || *at == '\\') buffer_text(b, "\\");
        if (*at < 32) buffer_format(b, "\\u%04x", (unsigned)*at);
        else buffer_add(b, (const char *)at, 1);
    }
    buffer_text(b, "\"");
}

static char peek(const Json *j, size_t at) { return at < j->size ? j->text[at] : 0; }
static void whitespace(const Json *j, size_t *at) {
    while (*at < j->size && strchr(" \t\r\n", j->text[*at]) && j->text[*at]) ++*at;
}
static bool digit(char c) { return c >= '0' && c <= '9'; }

static bool number(const Json *j, size_t *at) {
    if (peek(j, *at) == '-') ++*at;
    char first = peek(j, *at);
    if (!digit(first)) return false;
    ++*at;
    if (first != '0') while (digit(peek(j, *at))) ++*at;
    if (peek(j, *at) == '.') {
        ++*at;
        if (!digit(peek(j, *at))) return false;
        while (digit(peek(j, *at))) ++*at;
    }
    if (peek(j, *at) == 'e' || peek(j, *at) == 'E') {
        ++*at;
        if (peek(j, *at) == '+' || peek(j, *at) == '-') ++*at;
        if (!digit(peek(j, *at))) return false;
        while (digit(peek(j, *at))) ++*at;
    }
    return true;
}

static bool string(const Json *j, size_t *at) {
    ++*at;
    while (*at < j->size) {
        unsigned char c = (unsigned char)j->text[(*at)++];
        if (c == '"') return true;
        if (c < 32) return false;
        if (c != '\\') continue;
        c = (unsigned char)peek(j, *at);
        if (!c || !strchr("\"\\/bfnrtu", c)) return false;
        ++*at;
        if (c == 'u') {
            for (size_t k = 0; k < 4; ++k)
                if (!isxdigit((unsigned char)peek(j, (*at)++))) return false;
        }
    }
    return false;
}

static bool value(Json *j, size_t *at, unsigned depth) {
    if (depth >= 128) return false;
    whitespace(j, at);
    if (*at >= j->size) return false;
    size_t index = j->count++;
    if (index >= j->capacity) {
        j->capacity = j->capacity ? j->capacity * 2 : 64;
        j->tokens = lsp_resize(j->tokens, j->capacity * sizeof(*j->tokens));
    }
    size_t start = *at;
    char kind = peek(j, start);
    if (kind == '{' || kind == '[') {
        char close = kind == '{' ? '}' : ']';
        ++*at;
        whitespace(j, at);
        if (peek(j, *at) != close) {
            for (;;) {
                if (kind == '{') {
                    if (peek(j, *at) != '"' || !value(j, at, depth + 1)) return false;
                    whitespace(j, at);
                    if (peek(j, (*at)++) != ':') return false;
                }
                if (!value(j, at, depth + 1)) return false;
                whitespace(j, at);
                if (peek(j, *at) == close) break;
                if (peek(j, (*at)++) != ',') return false;
                whitespace(j, at);
            }
        }
        ++*at;
    } else if (kind == '"') {
        if (!string(j, at)) return false;
    } else if (digit(kind) || kind == '-') {
        if (!number(j, at)) return false;
        kind = '#';
    } else {
        const char *literal = kind == 't' ? "true" : kind == 'f' ? "false" : kind == 'n' ? "null" : "";
        size_t length = strlen(literal);
        if (!length || length > j->size - *at || memcmp(j->text + *at, literal, length))
            return false;
        *at += length;
    }
    j->tokens[index] = (JsonToken){start, *at, j->count, kind};
    return true;
}

bool json_parse(Json *j, const char *text, size_t size) {
    *j = (Json){.text=text, .size=size};
    size_t at = 0;
    if (!value(j, &at, 0)) return false;
    whitespace(j, &at);
    return at == size;
}

static unsigned hex4(const char *text) {
    unsigned value = 0;
    for (size_t i = 0; i < 4; ++i) {
        char c = text[i];
        value = value * 16 + (unsigned)(digit(c) ? c - '0' : tolower((unsigned char)c) - 'a' + 10);
    }
    return value;
}

static void utf8(Buffer *b, unsigned c) {
    unsigned char bytes[4];
    size_t n;
    if (c < 0x80) { bytes[0] = (unsigned char)c; n = 1; }
    else if (c < 0x800) { bytes[0] = (unsigned char)(0xc0 | c >> 6); n = 2; }
    else if (c < 0x10000) { bytes[0] = (unsigned char)(0xe0 | c >> 12); n = 3; }
    else { bytes[0] = (unsigned char)(0xf0 | c >> 18); n = 4; }
    for (size_t i = n; i > 1; c >>= 6) bytes[--i] = (unsigned char)(0x80 | (c & 63));
    buffer_add(b, (const char *)bytes, n);
}

char *json_string(const Json *j, size_t token, size_t *size) {
    if (token >= j->count || j->tokens[token].kind != '"') return NULL;
    JsonToken t = j->tokens[token];
    Buffer b = {0};
    buffer_text(&b, "");
    for (size_t i = t.start + 1; i < t.end - 1;) {
        char c = j->text[i++];
        if (c != '\\') { buffer_add(&b, &c, 1); continue; }
        c = j->text[i++];
        if (c == 'u') {
            unsigned scalar = hex4(j->text + i);
            i += 4;
            if (scalar >= 0xd800 && scalar <= 0xdbff) {
                if (t.end - 1 - i < 6 || j->text[i] != '\\' || j->text[i + 1] != 'u') goto invalid;
                unsigned low = hex4(j->text + i + 2);
                if (low < 0xdc00 || low > 0xdfff) goto invalid;
                scalar = 0x10000 + (scalar - 0xd800) * 1024 + low - 0xdc00;
                i += 6;
            } else if (scalar >= 0xdc00 && scalar <= 0xdfff) goto invalid;
            utf8(&b, scalar);
            continue;
        }
        const char *escapes = "bfnrt";
        const char *escaped = strchr(escapes, c);
        if (escaped) c = "\b\f\n\r\t"[escaped - escapes];
        buffer_add(&b, &c, 1);
    }
    if (size) *size = b.size;
    else if (memchr(b.data, 0, b.size)) goto invalid;
    return b.data;
invalid:
    free(b.data);
    return NULL;
}

size_t json_member(const Json *j, size_t token, const char *name) {
    if (token >= j->count || j->tokens[token].kind != '{') return JSON_NONE;
    for (size_t key = token + 1; key < j->tokens[token].next;) {
        size_t child = key + 1;
        char *text = json_string(j, key, NULL);
        bool match = text && !strcmp(text, name);
        free(text);
        if (match) return child;
        key = j->tokens[child].next;
    }
    return JSON_NONE;
}

bool json_integer(const Json *j, size_t token, int *out) {
    if (token >= j->count || j->tokens[token].kind != '#') return false;
    JsonToken t = j->tokens[token];
    char *end;
    errno = 0;
    long number_value = strtol(j->text + t.start, &end, 10);
    if (errno || end != j->text + t.end || number_value < INT_MIN || number_value > INT_MAX) return false;
    *out = (int)number_value;
    return true;
}
