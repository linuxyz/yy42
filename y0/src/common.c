#include "common.h"

#include <string.h>

#ifdef _WIN32
#include <windows.h>
#else
#include <limits.h>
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
