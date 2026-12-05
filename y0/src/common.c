#include "common.h"

#include <string.h>

#ifdef _WIN32
#include <windows.h>
#else
#include <iconv.h>
#include <langinfo.h>
#include <limits.h>
#include <locale.h>
#include <unistd.h>
#endif

struct ArenaChunk {
    ArenaChunk *next;
    size_t used;
    size_t cap;
    char data[];
};

void arena_init(Arena *a) {
    a->head = NULL;
}

void *arena_alloc(Arena *a, size_t n, size_t align) {
    if (align == 0) {
        align = 1;
    }
    if (align > 16) {
        align = 16;
    }
    ArenaChunk *c = a->head;
    size_t off = 0;
    if (c) {
        off = (c->used + (align - 1)) & ~(align - 1);
        if (n <= c->cap && off <= c->cap - n) {
            void *r = c->data + off;
            memset(r, 0, n);
            c->used = off + n;
            return r;
        }
    }
    size_t cap = 4096;
    while (cap < n + align + 64) {
        if (cap > SIZE_MAX / 2) {
            fprintf(stderr, "out of memory\n");
            exit(1);
        }
        cap *= 2;
    }
    ArenaChunk *nc = malloc(sizeof(ArenaChunk) + cap);
    if (!nc) {
        fprintf(stderr, "out of memory\n");
        exit(1);
    }
    nc->next = a->head;
    nc->used = 0;
    nc->cap = cap;
    a->head = nc;
    off = (align - 1) & ~(align - 1);
    void *r = nc->data + off;
    memset(r, 0, n);
    nc->used = off + n;
    return r;
}

char *arena_strndup(Arena *a, const char *s, size_t n) {
    char *d = arena_alloc(a, n + 1, 1);
    if (n) {
        memcpy(d, s, n);
    }
    d[n] = 0;
    return d;
}

char *arena_strdup(Arena *a, const char *s) {
    return arena_strndup(a, s, s ? strlen(s) : 0);
}

void arena_reset(Arena *a) {
    arena_free(a);
}

void arena_free(Arena *a) {
    ArenaChunk *c = a->head;
    while (c) {
        ArenaChunk *n = c->next;
        free(c);
        c = n;
    }
    a->head = NULL;
}

typedef struct MemNode {
    struct MemNode *prev;
    struct MemNode *next;
    size_t size;
} MemNode;

static MemNode *g_mem;

static MemNode *mem_node(void *p) {
    return (MemNode *)p - 1;
}

void *ymalloc(size_t n) {
    if (n == 0) {
        n = 1;
    }
    if (n > SIZE_MAX - sizeof(MemNode)) {
        fprintf(stderr, "out of memory\n");
        exit(1);
    }
    MemNode *b = malloc(sizeof(MemNode) + n);
    if (!b) {
        fprintf(stderr, "out of memory\n");
        exit(1);
    }
    memset(b + 1, 0, n);
    b->size = n;
    b->prev = NULL;
    b->next = g_mem;
    if (g_mem) {
        g_mem->prev = b;
    }
    g_mem = b;
    return b + 1;
}

void *yrealloc(void *p, size_t n) {
    if (!p) {
        return ymalloc(n);
    }
    if (n == 0) {
        n = 1;
    }
    MemNode *b = mem_node(p);
    size_t old = b->size;
    if (b->prev) {
        b->prev->next = b->next;
    } else {
        g_mem = b->next;
    }
    if (b->next) {
        b->next->prev = b->prev;
    }
    if (n > SIZE_MAX - sizeof(MemNode)) {
        fprintf(stderr, "out of memory\n");
        exit(1);
    }
    MemNode *nb = realloc(b, sizeof(MemNode) + n);
    if (!nb) {
        fprintf(stderr, "out of memory\n");
        exit(1);
    }
    if (n > old) {
        memset((char *)(nb + 1) + old, 0, n - old);
    }
    nb->size = n;
    nb->prev = NULL;
    nb->next = g_mem;
    if (g_mem) {
        g_mem->prev = nb;
    }
    g_mem = nb;
    return nb + 1;
}

void yfree(void *p) {
    if (!p) {
        return;
    }
    MemNode *b = mem_node(p);
    if (b->prev) {
        b->prev->next = b->next;
    } else {
        g_mem = b->next;
    }
    if (b->next) {
        b->next->prev = b->prev;
    }
    free(b);
}

char *ystrndup(const char *s, size_t n) {
    char *d = ymalloc(n + 1);
    if (n) {
        memcpy(d, s, n);
    }
    d[n] = 0;
    return d;
}

void ymem_shutdown(void) {
    while (g_mem) {
        MemNode *b = g_mem;
        g_mem = b->next;
        free(b);
    }
}

static void vdiag(Diag *d, SrcPos pos, const char *sev, const char *fmt, va_list ap) {
    (void)d;
    if (pos.file && pos.line > 0) {
        fprintf(stderr, "%s:%d:%d: %s: ", pos.file, pos.line, pos.col, sev);
    } else {
        fprintf(stderr, "%s: ", sev);
    }
    vfprintf(stderr, fmt, ap);
    fputc('\n', stderr);
}

void diag_error(Diag *d, SrcPos pos, const char *fmt, ...) {
    if (d && d->spec) {
        d->spec_errors++;
        return;
    }
    va_list ap;
    va_start(ap, fmt);
    vdiag(d, pos, "error", fmt, ap);
    va_end(ap);
    if (d) {
        d->nerror++;
    }
}

void diag_warn(Diag *d, SrcPos pos, const char *fmt, ...) {
    if (d && d->spec) {
        return;
    }
    va_list ap;
    va_start(ap, fmt);
    vdiag(d, pos, "warning", fmt, ap);
    va_end(ap);
    if (d) {
        d->nwarning++;
    }
}

void diag_note(Diag *d, const char *fmt, ...) {
    (void)d;
    va_list ap;
    va_start(ap, fmt);
    fputs("error: ", stderr);
    vfprintf(stderr, fmt, ap);
    fputc('\n', stderr);
    va_end(ap);
}

char *read_file_bin(const char *path, size_t *out_n) {
    FILE *f = fopen(path, "rb");
    if (!f) {
        return NULL;
    }
    if (fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        return NULL;
    }
    long sz = ftell(f);
    if (sz < 0) {
        fclose(f);
        return NULL;
    }
    if (fseek(f, 0, SEEK_SET) != 0) {
        fclose(f);
        return NULL;
    }
    char *buf = ymalloc((size_t)sz + 1);
    size_t n = fread(buf, 1, (size_t)sz, f);
    fclose(f);
    if (n != (size_t)sz) {
        yfree(buf);
        return NULL;
    }
    buf[n] = 0;
    if (out_n) {
        *out_n = n;
    }
    return buf;
}

bool path_is_abs(const char *p) {
    if (!p || !p[0]) {
        return false;
    }
#ifdef _WIN32
    if (p[0] == '/' || p[0] == '\\') {
        return true;
    }
    return p[1] == ':' && ((p[0] >= 'A' && p[0] <= 'Z') || (p[0] >= 'a' && p[0] <= 'z'));
#else
    return p[0] == '/';
#endif
}

char *path_dirname(const char *path) {
    if (!path) {
        return ystrndup(".", 1);
    }
    size_t n = strlen(path);
    while (n > 1 && (path[n - 1] == '/' || path[n - 1] == '\\')) {
        n--;
    }
    size_t slash = n;
    while (slash > 0 && path[slash - 1] != '/' && path[slash - 1] != '\\') {
        slash--;
    }
    if (slash == 0) {
        return ystrndup(".", 1);
    }
    if (slash == 1) {
        return ystrndup("/", 1);
    }
    return ystrndup(path, slash - 1);
}

char *path_join(const char *dir, const char *rel) {
    size_t nd = strlen(dir);
    size_t nr = strlen(rel);
    int need_slash = !(nd > 0 && (dir[nd - 1] == '/' || dir[nd - 1] == '\\'));
    char *s = ymalloc(nd + nr + (need_slash ? 2 : 1));
    memcpy(s, dir, nd);
    size_t i = nd;
    if (need_slash) {
        s[i++] = '/';
    }
    memcpy(s + i, rel, nr);
    s[i + nr] = 0;
    return s;
}

char *path_abs(const char *path) {
#ifdef _WIN32
    char *buf = ymalloc(MAX_PATH);
    if (!_fullpath(buf, path, MAX_PATH)) {
        yfree(buf);
        return NULL;
    }
    return buf;
#else
    char *r = realpath(path, NULL);
    if (!r) {
        return NULL;
    }
    char *y = ystrndup(r, strlen(r));
    free(r);
    return y;
#endif
}

char *exe_path(void) {
#ifdef _WIN32
    char *buf = ymalloc(MAX_PATH);
    DWORD n = GetModuleFileNameA(NULL, buf, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) {
        yfree(buf);
        return NULL;
    }
    return buf;
#else
    char buf[4096];
    ssize_t n = readlink("/proc/self/exe", buf, sizeof buf - 1);
    if (n < 0) {
        return NULL;
    }
    buf[n] = 0;
    return ystrndup(buf, (size_t)n);
#endif
}

int utf8_decode(const unsigned char *s, size_t n, size_t *adv) {
    if (n == 0) {
        return -1;
    }
    unsigned char c = s[0];
    if (c <= 0x7F) {
        *adv = 1;
        return c;
    }
    int need = 0;
    uint32_t cp = 0;
    uint32_t minv = 0;
    if ((c & 0xE0) == 0xC0) {
        need = 2;
        cp = c & 0x1F;
        minv = 0x80;
    } else if ((c & 0xF0) == 0xE0) {
        need = 3;
        cp = c & 0x0F;
        minv = 0x800;
    } else if ((c & 0xF8) == 0xF0) {
        need = 4;
        cp = c & 0x07;
        minv = 0x10000;
    } else {
        return -1;
    }
    if (n < (size_t)need) {
        return -1;
    }
    for (int i = 1; i < need; i++) {
        if ((s[i] & 0xC0) != 0x80) {
            return -1;
        }
        cp = (cp << 6) | (s[i] & 0x3F);
    }
    if (cp < minv || cp > 0x10FFFF) {
        return -1;
    }
    if (cp >= 0xD800 && cp <= 0xDFFF) {
        return -1;
    }
    *adv = (size_t)need;
    return (int)cp;
}

int utf8_encode(uint32_t cp, unsigned char out[4]) {
    if (cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) {
        return -1;
    }
    if (cp <= 0x7F) {
        out[0] = (unsigned char)cp;
        return 1;
    }
    if (cp <= 0x7FF) {
        out[0] = (unsigned char)(0xC0 | (cp >> 6));
        out[1] = (unsigned char)(0x80 | (cp & 0x3F));
        return 2;
    }
    if (cp <= 0xFFFF) {
        out[0] = (unsigned char)(0xE0 | (cp >> 12));
        out[1] = (unsigned char)(0x80 | ((cp >> 6) & 0x3F));
        out[2] = (unsigned char)(0x80 | (cp & 0x3F));
        return 3;
    }
    out[0] = (unsigned char)(0xF0 | (cp >> 18));
    out[1] = (unsigned char)(0x80 | ((cp >> 12) & 0x3F));
    out[2] = (unsigned char)(0x80 | ((cp >> 6) & 0x3F));
    out[3] = (unsigned char)(0x80 | (cp & 0x3F));
    return 4;
}

static int ends_with(const char *s, const char *suf) {
    size_t n = strlen(s);
    size_t m = strlen(suf);
    return n >= m && strcmp(s + n - m, suf) == 0;
}

static const char *host_codeset(void) {
    static char buf[64];
    static int ready;
    if (ready) {
        return buf;
    }
    ready = 1;
#ifdef _WIN32
    snprintf(buf, sizeof buf, "cp%u", GetACP());
#else
    /* Read the locale codeset, then restore the C ctype so identifiers stay ASCII. */
    char *old = setlocale(LC_CTYPE, NULL);
    char *saved = old ? ystrndup(old, strlen(old)) : NULL;
    setlocale(LC_CTYPE, "");
    const char *cs = nl_langinfo(CODESET);
    if (!cs || !cs[0]) {
        cs = "UTF-8";
    }
    snprintf(buf, sizeof buf, "%s", cs);
    if (saved) {
        setlocale(LC_CTYPE, saved);
        yfree(saved);
    }
#endif
    return buf;
}

static size_t line_span(const unsigned char *s, size_t n, size_t i, size_t *next) {
    size_t j = i;
    while (j < n && s[j] != '\n') {
        j++;
    }
    size_t end = j;
    if (end > i && s[end - 1] == '\r') {
        end--;
    }
    *next = j < n ? j + 1 : j;
    return end;
}

static size_t skip_line_ws(const unsigned char *s, size_t b, size_t e) {
    while (b < e && (s[b] == ' ' || s[b] == '\t' || s[b] == '\f')) {
        b++;
    }
    return b;
}

static int is_shebang_line(const unsigned char *s, size_t b, size_t e) {
    size_t i = skip_line_ws(s, b, e);
    return i + 1 < e && s[i] == '#' && s[i + 1] == '!';
}

/* A line that may precede a cookie on the next line: blank, //, block comment, or shebang. */
static int opening_line(const unsigned char *s, size_t b, size_t e) {
    size_t i = skip_line_ws(s, b, e);
    if (i >= e) {
        return 1;
    }
    if (is_shebang_line(s, b, e)) {
        return 1;
    }
    if (i + 1 < e && s[i] == '/' && (s[i + 1] == '/' || s[i + 1] == '*')) {
        return 1;
    }
    return 0;
}

/* Cookie on an opening line: hash coding, slash-slash coding, or a block comment. A hash-bang shebang is not a cookie. */
static int cookie_on_line(const unsigned char *s, size_t b, size_t e, char *out, size_t outn) {
    size_t i = skip_line_ws(s, b, e);
    if (i >= e) {
        return 0;
    }
    if (s[i] == '#' && i + 1 < e && s[i + 1] == '!') {
        return 0;
    }
    int hash = s[i] == '#';
    int slash = i + 1 < e && s[i] == '/' && (s[i + 1] == '/' || s[i + 1] == '*');
    if (!hash && !slash) {
        return 0;
    }
    for (; i + 6 <= e; i++) {
        if (memcmp(s + i, "coding", 6) != 0) {
            continue;
        }
        size_t k = i + 6;
        if (k >= e || (s[k] != ':' && s[k] != '=')) {
            continue;
        }
        k++;
        while (k < e && (s[k] == ' ' || s[k] == '\t')) {
            k++;
        }
        size_t ns = 0;
        while (k < e) {
            unsigned char c = s[k];
            int ok = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.';
            if (!ok) {
                break;
            }
            if (ns + 1 < outn) {
                out[ns++] = (char)c;
            }
            k++;
        }
        if (!ns) {
            return 0;
        }
        out[ns] = 0;
        return 1;
    }
    return 0;
}

/* Drop opening lines after decoding. Cookie and shebang lines are ASCII, so line breaks survive. */
static char *drop_lines(char *s, size_t n, int drop1, int drop2, size_t *out_n) {
    if (!drop1 && !drop2) {
        *out_n = n;
        return s;
    }
    char *dst = ymalloc(n + 1);
    size_t w = 0;
    size_t i = 0;
    int line = 1;
    while (i < n) {
        size_t next = 0;
        line_span((const unsigned char *)s, n, i, &next);
        if (next < i) {
            break;
        }
        int drop = (line == 1 && drop1) || (line == 2 && drop2);
        if (!drop) {
            memcpy(dst + w, s + i, next - i);
            w += next - i;
        }
        if (next == i) {
            break;
        }
        i = next;
        line++;
    }
    dst[w] = 0;
    yfree(s);
    *out_n = w;
    return dst;
}

static void norm_enc(char *s) {
    for (char *p = s; *p; p++) {
        if (*p >= 'A' && *p <= 'Z') {
            *p = (char)(*p - 'A' + 'a');
        }
        if (*p == '_') {
            *p = '-';
        }
    }
}

static int is_utf8_name(const char *s) {
    return strcmp(s, "utf-8") == 0 || strcmp(s, "utf8") == 0 || strcmp(s, "utf-8-sig") == 0;
}

#ifdef _WIN32
static unsigned win_cp(const char *norm, int *ok) {
    *ok = 1;
    if (is_utf8_name(norm)) return 65001;
    if (strcmp(norm, "latin-1") == 0 || strcmp(norm, "latin1") == 0 || strcmp(norm, "iso-8859-1") == 0 ||
        strcmp(norm, "iso8859-1") == 0) return 28591;
    if (strcmp(norm, "gbk") == 0 || strcmp(norm, "cp936") == 0) return 936;
    if (strcmp(norm, "gb18030") == 0) return 54936;
    if (strcmp(norm, "big5") == 0 || strcmp(norm, "cp950") == 0) return 950;
    if (strcmp(norm, "cp1252") == 0 || strcmp(norm, "windows-1252") == 0) return 1252;
    if (strcmp(norm, "ascii") == 0 || strcmp(norm, "us-ascii") == 0) return 20127;
    /* A numeric cpNNNN name. */
    if (norm[0] == 'c' && norm[1] == 'p') {
        unsigned v = 0;
        const char *p = norm + 2;
        if (!*p) { *ok = 0; return 0; }
        while (*p >= '0' && *p <= '9') {
            v = v * 10u + (unsigned)(*p - '0');
            p++;
        }
        if (*p) { *ok = 0; return 0; }
        return v;
    }
    *ok = 0;
    return 0;
}
#endif

#ifndef _WIN32
static const char *iconv_charset(const char *norm) {
    if (is_utf8_name(norm)) {
        return "UTF-8";
    }
    if (strcmp(norm, "latin-1") == 0 || strcmp(norm, "latin1") == 0 || strcmp(norm, "iso-8859-1") == 0 ||
        strcmp(norm, "iso8859-1") == 0) {
        return "ISO-8859-1";
    }
    if (strcmp(norm, "gbk") == 0 || strcmp(norm, "cp936") == 0) {
        return "GBK";
    }
    if (strcmp(norm, "gb18030") == 0) {
        return "GB18030";
    }
    if (strcmp(norm, "big5") == 0 || strcmp(norm, "cp950") == 0) {
        return "BIG5";
    }
    if (strcmp(norm, "cp1252") == 0 || strcmp(norm, "windows-1252") == 0) {
        return "CP1252";
    }
    if (strcmp(norm, "ascii") == 0 || strcmp(norm, "us-ascii") == 0) {
        return "ASCII";
    }
    return norm;
}
#endif

static int utf8_ok(const unsigned char *s, size_t n, int ascii_only) {
    size_t i = 0;
    while (i < n) {
        if (ascii_only && s[i] >= 0x80) {
            return 0;
        }
        size_t adv = 0;
        if (utf8_decode(s + i, n - i, &adv) < 0 || adv == 0) {
            return 0;
        }
        i += adv;
    }
    return 1;
}

static char *copy_bytes(const unsigned char *s, size_t n, size_t *out_n) {
    char *o = ymalloc(n + 1);
    memcpy(o, s, n);
    o[n] = 0;
    *out_n = n;
    return o;
}

/* 0 ok, 1 bad bytes, 2 unknown charset. */
static int convert_to_utf8(const char *charset, const unsigned char *s, size_t n, char **out, size_t *out_n) {
    int ascii = strcmp(charset, "ASCII") == 0 || strcmp(charset, "ascii") == 0 || strcmp(charset, "us-ascii") == 0;
    if (ascii || is_utf8_name(charset) || strcmp(charset, "UTF-8") == 0) {
        if (!utf8_ok(s, n, ascii)) {
            return 1;
        }
        *out = copy_bytes(s, n, out_n);
        return 0;
    }
#ifdef _WIN32
    int ok = 0;
    unsigned cp = win_cp(charset, &ok);
    if (!ok) {
        return 2;
    }
    if (n > (size_t)0x7fffffff) {
        return 1;
    }
    int wlen = MultiByteToWideChar(cp, MB_ERR_INVALID_CHARS, (const char *)s, (int)n, NULL, 0);
    if (wlen < 0) {
        return 1;
    }
    wchar_t *wide = ymalloc(((size_t)wlen + 1) * sizeof(wchar_t));
    if (wlen && MultiByteToWideChar(cp, MB_ERR_INVALID_CHARS, (const char *)s, (int)n, wide, wlen) != wlen) {
        yfree(wide);
        return 1;
    }
    int ulen = WideCharToMultiByte(65001, 0, wide, wlen, NULL, 0, NULL, NULL);
    if (ulen < 0) {
        yfree(wide);
        return 1;
    }
    char *dst = ymalloc((size_t)ulen + 1);
    if (ulen && WideCharToMultiByte(65001, 0, wide, wlen, dst, ulen, NULL, NULL) != ulen) {
        yfree(wide);
        yfree(dst);
        return 1;
    }
    yfree(wide);
    dst[ulen] = 0;
    *out = dst;
    *out_n = (size_t)ulen;
    return 0;
#else
    const char *ic = iconv_charset(charset);
    iconv_t cd = iconv_open("UTF-8", ic);
    if (cd == (iconv_t)-1) {
        return 2;
    }
    size_t cap = n * 4 + 4;
    char *dst = ymalloc(cap);
    char *inbuf = ymalloc(n ? n : 1);
    memcpy(inbuf, s, n);
    char *ip = inbuf;
    size_t ileft = n;
    char *op = dst;
    size_t oleft = cap;
    size_t rc = iconv(cd, &ip, &ileft, &op, &oleft);
    iconv_close(cd);
    yfree(inbuf);
    if (rc == (size_t)-1) {
        yfree(dst);
        return 1;
    }
    size_t got = cap - oleft;
    dst[got] = 0;
    *out = dst;
    *out_n = got;
    return 0;
#endif
}

char *source_decode(const char *path, const char *bytes, size_t n, size_t *out_n) {
    const unsigned char *s = (const unsigned char *)(bytes ? bytes : "");
    int bom = 0;
    if (n >= 3 && s[0] == 0xEF && s[1] == 0xBB && s[2] == 0xBF) {
        bom = 1;
        s += 3;
        n -= 3;
    }
    int y1 = path && ends_with(path, ".y1");
    if (!y1) {
        if (!utf8_ok(s, n, 0)) {
            fprintf(stderr, "%s:1:1: error: source is not valid UTF-8\n", path ? path : "?");
            return NULL;
        }
        return copy_bytes(s, n, out_n);
    }
    char cookie[64];
    cookie[0] = 0;
    int have = 0;
    int drop1 = 0;
    int drop2 = 0;
    if (n) {
        size_t next = 0;
        size_t end = line_span(s, n, 0, &next);
        if (cookie_on_line(s, 0, end, cookie, sizeof cookie)) {
            have = 1;
            drop1 = 1;
        } else if (opening_line(s, 0, end)) {
            if (is_shebang_line(s, 0, end)) {
                drop1 = 1;
            }
            if (next < n) {
                size_t next2 = 0;
                size_t end2 = line_span(s, n, next, &next2);
                if (cookie_on_line(s, next, end2, cookie, sizeof cookie)) {
                    have = 1;
                    drop2 = 1;
                }
            }
        }
    }
    const char *charset = NULL;
    if (have) {
        norm_enc(cookie);
        charset = cookie;
        if (bom && !is_utf8_name(cookie)) {
            fprintf(stderr, "%s:1:1: error: UTF-8 BOM with a non-UTF-8 encoding declaration\n", path);
            return NULL;
        }
    } else if (bom) {
        charset = "UTF-8";
    } else {
        charset = host_codeset();
    }
    char *out = NULL;
    int rc = convert_to_utf8(charset, s, n, &out, out_n);
    if (rc == 2) {
        fprintf(stderr, "%s:1:1: error: unknown encoding '%s'\n", path, have ? cookie : charset);
        return NULL;
    }
    if (rc != 0) {
        fprintf(stderr, "%s:1:1: error: source is not valid %s\n", path, charset);
        return NULL;
    }
    return drop_lines(out, *out_n, drop1, drop2, out_n);
}
