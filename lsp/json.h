#ifndef Y1_LSP_JSON_H
#define Y1_LSP_JSON_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct { size_t start, end, next; char kind; } JsonToken;
typedef struct { const char *text; size_t size, count, capacity; JsonToken *tokens; } Json;
typedef struct { char *data; size_t size, capacity; } Buffer;

#define JSON_NONE SIZE_MAX
bool json_parse(Json *, const char *, size_t);
size_t json_member(const Json *, size_t, const char *);
char *json_string(const Json *, size_t, size_t *size);
bool json_integer(const Json *, size_t, int *);
void buffer_add(Buffer *, const char *, size_t);
void buffer_text(Buffer *, const char *);
void buffer_quote(Buffer *, const char *);
void buffer_format(Buffer *, const char *, ...);
void *lsp_resize(void *, size_t);
char *lsp_copy(const char *, size_t);

#endif
