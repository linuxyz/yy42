#ifndef YY_LEX_H
#define YY_LEX_H

#include "common.h"

typedef enum TkKind {
    TK_EOF = 0,
    TK_NL,
    TK_IDENT,
    TK_INT,
    TK_FLOAT,
    TK_STR,
    TK_CHAR,
    TK_DOLLAR,
    TK_BAD,
    TK_LPAREN,
    TK_RPAREN,
    TK_LBRACK,
    TK_RBRACK,
    TK_LBRACE,
    TK_RBRACE,
    TK_COMMA,
    TK_SEMI,
    TK_COLON,
    TK_DOT,
    TK_QMARK,
    TK_PLUS,
    TK_MINUS,
    TK_STAR,
    TK_SLASH,
    TK_PERCENT,
    TK_BANG,
    TK_TILDE,
    TK_AMP,
    TK_PIPE,
    TK_CARET,
    TK_AND,
    TK_OR,
    TK_EQEQ,
    TK_NE,
    TK_LT,
    TK_GT,
    TK_LE,
    TK_GE,
    TK_SHL,
    TK_SHR,
    TK_EQ,
    TK_PLUS_EQ,
    TK_MINUS_EQ,
    TK_STAR_EQ,
    TK_SLASH_EQ,
    TK_PERCENT_EQ,
    TK_SHL_EQ,
    TK_SHR_EQ,
    TK_AMP_EQ,
    TK_PIPE_EQ,
    TK_CARET_EQ,
    TK_KW_BOOL,
    TK_KW_CHAR,
    TK_KW_STR,
    TK_KW_I8,
    TK_KW_I16,
    TK_KW_I32,
    TK_KW_I64,
    TK_KW_I128,
    TK_KW_I256,
    TK_KW_U8,
    TK_KW_U16,
    TK_KW_U32,
    TK_KW_U64,
    TK_KW_U128,
    TK_KW_U256,
    TK_KW_F32,
    TK_KW_F64,
    TK_KW_TRUE,
    TK_KW_FALSE,
    TK_KW_NIL,
    TK_KW_STRUCT,
    TK_KW_CLASS,
    TK_KW_USING,
    TK_KW_CONST,
    TK_KW_IF,
    TK_KW_ELSE,
    TK_KW_WHILE,
    TK_KW_FOR,
    TK_KW_IN,
    TK_KW_THIS,
    TK_KW_SWITCH,
    TK_KW_CASE,
    TK_KW_DEFAULT,
    TK_KW_BREAK,
    TK_KW_CONTINUE,
    TK_KW_RETURN,
    TK_KW_IMPORT,
    TK_KW_AS,
    TK_KW_FN,
    TK_KW_NEW,
    TK_KW_SIZEOF,
    TK_KW_EXTERN,
    TK_RESERVED
} TkKind;

typedef struct Token {
    TkKind kind;
    SrcPos pos;
    const char *text;
    size_t len;
    int base;
    int32_t ch;
    bool dollar_count;
    bool dollar_big;
    uint64_t dollar_u;
    bool f32;
    bool f64;
    const char *msg;
} Token;

typedef struct TokBuf {
    Token *toks;
    int n;
} TokBuf;

int lex_source(const char *file, const char *src, size_t n, Arena *ar, Diag *diag, TokBuf *out);
void tokbuf_free(TokBuf *b);
const char *tk_name(TkKind k);

#endif
