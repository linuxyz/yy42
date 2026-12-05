#ifndef YY_ARENA_H
#define YY_ARENA_H

#include <stddef.h>
#include <stdint.h>

typedef struct yy_arena yy_arena;

yy_arena *yy_arena_new(void);
void yy_arena_free(yy_arena *a);
void *yy_arena_alloc(yy_arena *a, size_t size, size_t align);
char *yy_arena_str(yy_arena *a, const char *s, size_t n);
char *yy_arena_cstr(yy_arena *a, const char *s);

#endif
