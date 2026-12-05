#ifndef YY_COMMON_H
#define YY_COMMON_H

#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

typedef struct SrcPos {
    const char *file;
    int line;
    int col;
} SrcPos;

typedef struct ArenaChunk ArenaChunk;
typedef struct Arena {
    ArenaChunk *head;
} Arena;

void arena_init(Arena *a);
void *arena_alloc(Arena *a, size_t n, size_t align);
char *arena_strndup(Arena *a, const char *s, size_t n);
char *arena_strdup(Arena *a, const char *s);
void arena_reset(Arena *a);
void arena_free(Arena *a);

void *ymalloc(size_t n);
void *yrealloc(void *p, size_t n);
void yfree(void *p);
char *ystrndup(const char *s, size_t n);
void ymem_shutdown(void);

typedef struct Diag {
    int nerror;
    int nwarning;
    int spec_errors;
    bool spec;
} Diag;

void diag_error(Diag *d, SrcPos pos, const char *fmt, ...);
void diag_warn(Diag *d, SrcPos pos, const char *fmt, ...);
void diag_note(Diag *d, const char *fmt, ...);

char *read_file_bin(const char *path, size_t *out_n);
/* Decode a source file to UTF-8 without a BOM. .y1 follows NFR-Y1 encoding.
   On failure prints an error and returns NULL. */
char *source_decode(const char *path, const char *bytes, size_t n, size_t *out_n);
bool path_is_abs(const char *p);
char *path_dirname(const char *path);
char *path_join(const char *dir, const char *rel);
char *path_abs(const char *path);
char *exe_path(void);

/* UTF-8. utf8_decode returns a scalar, or -1 if invalid. */
int utf8_decode(const unsigned char *s, size_t n, size_t *adv);
int utf8_encode(uint32_t cp, unsigned char out[4]);

#endif
