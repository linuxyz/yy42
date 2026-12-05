#ifndef YY_LEXER_H
#define YY_LEXER_H

#include "arena.h"
#include "yy.h"

typedef struct yy_token {
    int kind;
    uint32_t line;
    uint32_t col;
    uint32_t offset;
    uint32_t length; /* lexeme byte length in source */
    const char *text;
    size_t text_len;
    uint64_t uval;
    int has_uval;
    int aux;
} yy_token;

typedef struct yy_lex_out {
    yy_token *toks;
    size_t count;
    yy_error *errors;
    int error_count;
} yy_lex_out;

/* Tokens and error strings are allocated in `a`. `out->toks` is malloc'd
   and must be freed by the caller (the token text itself lives in `a`). */
void yy_tokenize(yy_arena *a, const char *filename, const char *src, size_t len,
                 yy_lex_out *out);

#endif
