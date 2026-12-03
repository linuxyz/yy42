#ifndef YY_H
#define YY_H

/*
 * y0 lexer and parser (NFR-Y0).
 *
 * Portable C99. Pointer width is not assumed. `long` is not used for
 * values that must be 64-bit: Windows win32 is ILP32 (`long` is 32-bit)
 * and Linux amd64 is LP64 (`long` is 64-bit). Wide integers stay in
 * uint32_t / uint64_t, or in digit strings when the literal does not fit.
 */

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct yy_node yy_node;

typedef struct yy_error {
    uint32_t line;
    uint32_t col;
    const char *message;
    struct yy_error *next;
} yy_error;

typedef struct yy_result {
    yy_node *root;
    yy_error *errors;
    int error_count;
    const char *filename;
    void *arena;
} yy_result;

/* Parse a complete y0 source buffer. `src` is not required to be NUL-terminated.
   The result owns every pointer it returns; free it with yy_result_free. */
yy_result *yy_parse(const char *filename, const char *src, size_t len);
void yy_result_free(yy_result *r);

/* Pretty-print an AST. The returned buffer is malloc'd; caller frees it.
   Returns NULL if `n` is NULL. */
char *yy_dump(const yy_node *n);

typedef enum yy_tok_kind {
    YY_EOF = 0,
    YY_NEWLINE,
    YY_IDENT,
    YY_PLACE,         /* lone `_` */
    YY_DOLLAR,        /* $0, $1, $10, ... */
    YY_DOLLAR_COUNT,  /* $# */
    YY_INT,
    YY_FLOAT,
    YY_CHAR,
    YY_STRING,
    YY_RESERVED,

    YY_AS,
    YY_BOOL_KW,
    YY_BREAK,
    YY_CASE,
    YY_CHAR_KW,
    YY_CLASS,
    YY_CONST,
    YY_CONTINUE,
    YY_DEFAULT,
    YY_ELSE,
    YY_F32_KW,
    YY_F64_KW,
    YY_FALSE,
    YY_FN,
    YY_FOR,
    YY_I128,
    YY_I16,
    YY_I256,
    YY_I32,
    YY_I64,
    YY_I8,
    YY_IF,
    YY_IMPORT,
    YY_IN,
    YY_NEW,
    YY_NIL,
    YY_RETURN,
    YY_SIZEOF,
    YY_STR_KW,
    YY_STRUCT,
    YY_SWITCH,
    YY_THIS,
    YY_TRUE,
    YY_U128,
    YY_U16,
    YY_U256,
    YY_U32,
    YY_U64,
    YY_U8,
    YY_USING,
    YY_WHILE,

    YY_LPAREN,
    YY_RPAREN,
    YY_LBRACK,
    YY_RBRACK,
    YY_LBRACE,
    YY_RBRACE,
    YY_COMMA,
    YY_SEMI,
    YY_COLON,
    YY_DOT,
    YY_QUESTION,

    YY_PLUS,
    YY_MINUS,
    YY_STAR,
    YY_SLASH,
    YY_PERCENT,
    YY_BANG,
    YY_TILDE,
    YY_AMP,
    YY_CARET,
    YY_PIPE,

    YY_EQ,
    YY_LT,
    YY_GT,
    YY_PLUS_EQ,
    YY_MINUS_EQ,
    YY_STAR_EQ,
    YY_SLASH_EQ,
    YY_PERCENT_EQ,
    YY_AMP_EQ,
    YY_CARET_EQ,
    YY_PIPE_EQ,
    YY_LT_LT,
    YY_GT_GT,
    YY_LT_LT_EQ,
    YY_GT_GT_EQ,
    YY_EQ_EQ,
    YY_BANG_EQ,
    YY_LT_EQ,
    YY_GT_EQ,
    YY_AMP_AMP,
    YY_PIPE_PIPE,

    /* Recognized so they are not split into other operators, then rejected. */
    YY_ARROW,       /* -> */
    YY_PLUS_PLUS,   /* ++ */
    YY_MINUS_MINUS, /* -- */

    YY_ERROR
} yy_tok_kind;

typedef struct yy_tok_info {
    int kind;
    uint32_t line;
    uint32_t col;
    const char *text; /* decoded or canonical form; may be NULL */
    size_t text_len;
    const char *lexeme; /* source slice; may be NULL for synthesized tokens */
    size_t lexeme_len;
    uint64_t uval;
    int has_uval;
    int aux; /* integer base, float suffix (0/32/64), or 1 if empty char */
} yy_tok_info;

typedef struct yy_lex_result {
    yy_tok_info *toks;
    size_t count;
    yy_error *errors;
    int error_count;
    void *arena;
} yy_lex_result;

yy_lex_result *yy_lex(const char *filename, const char *src, size_t len);
void yy_lex_free(yy_lex_result *r);
const char *yy_tok_name(int kind);

#ifdef __cplusplus
}
#endif

#endif
