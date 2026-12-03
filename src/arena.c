#include "arena.h"

#include <stdlib.h>
#include <string.h>

/* ILP32 (Windows win32) and LP64 (Linux amd64) both provide these widths.
   Pointers are not assumed to be 8 bytes, and `long` is not used as int64. */
typedef char yy_assert_u32[(sizeof(uint32_t) == 4) ? 1 : -1];
typedef char yy_assert_u64[(sizeof(uint64_t) == 8) ? 1 : -1];
typedef char yy_assert_int[(sizeof(int) >= 4) ? 1 : -1];

enum { YY_BLOCK_SIZE = 16384 };

typedef struct yy_block {
    struct yy_block *next;
    size_t used;
    size_t cap;
    unsigned char *data;
} yy_block;

struct yy_arena {
    yy_block *head;
};

static yy_block *yy_block_new(size_t cap) {
    yy_block *b = (yy_block *)malloc(sizeof(*b));
    if (!b) {
        return NULL;
    }
    if (cap < YY_BLOCK_SIZE) {
        cap = YY_BLOCK_SIZE;
    }
    b->data = (unsigned char *)malloc(cap);
    if (!b->data) {
        free(b);
        return NULL;
    }
    b->next = NULL;
    b->used = 0;
    b->cap = cap;
    return b;
}

yy_arena *yy_arena_new(void) {
    yy_arena *a = (yy_arena *)malloc(sizeof(*a));
    if (!a) {
        return NULL;
    }
    a->head = yy_block_new(YY_BLOCK_SIZE);
    if (!a->head) {
        free(a);
        return NULL;
    }
    return a;
}

void yy_arena_free(yy_arena *a) {
    yy_block *b;
    if (!a) {
        return;
    }
    b = a->head;
    while (b) {
        yy_block *n = b->next;
        free(b->data);
        free(b);
        b = n;
    }
    free(a);
}

void *yy_arena_alloc(yy_arena *a, size_t size, size_t align) {
    yy_block *b;
    size_t off;
    if (!a || !a->head) {
        return NULL;
    }
    if (align == 0) {
        align = 1;
    }
    b = a->head;
    off = (b->used + (align - 1)) & ~(align - 1);
    if (size > b->cap || off > b->cap - size) {
        size_t cap = YY_BLOCK_SIZE;
        yy_block *n;
        if (size + align > cap) {
            cap = size + align;
        }
        n = yy_block_new(cap);
        if (!n) {
            return NULL;
        }
        n->next = a->head;
        a->head = n;
        b = n;
        off = (align - 1) & ~(align - 1); /* 0 when align is a power of two */
        off = 0;
    }
    b->used = off + size;
    return b->data + off;
}

char *yy_arena_str(yy_arena *a, const char *s, size_t n) {
    char *d = (char *)yy_arena_alloc(a, n + 1, 1);
    if (!d) {
        return NULL;
    }
    if (n && s) {
        memcpy(d, s, n);
    }
    d[n] = '\0';
    return d;
}

char *yy_arena_cstr(yy_arena *a, const char *s) {
    if (!s) {
        s = "";
    }
    return yy_arena_str(a, s, strlen(s));
}
