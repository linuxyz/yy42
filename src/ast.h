#ifndef YY_AST_H
#define YY_AST_H

#include "yy.h"

#include <stddef.h>
#include <stdint.h>

typedef enum yy_kind {
    YN_MODULE = 1,
    YN_IMPORT,
    YN_USING,
    YN_STRUCT_DEF,
    YN_CLASS_DEF,
    YN_FIELD,
    YN_FN_DEF,
    YN_DTOR,
    YN_PARAM,
    YN_VAR,
    YN_BLOCK,
    YN_EMPTY,
    YN_IF,
    YN_WHILE,
    YN_FOR,
    YN_FOR_IN,
    YN_SWITCH,
    YN_CASE,
    YN_BREAK,
    YN_CONTINUE,
    YN_RETURN,
    YN_ASSIGN,
    YN_EXPR_STMT,
    YN_TY_BUILTIN,
    YN_TY_NAME,
    YN_TY_FN,
    YN_TY_ARRAY,
    YN_TY_GROUP,
    YN_TY_RESULTS,
    YN_LIT_INT,
    YN_LIT_FLOAT,
    YN_LIT_CHAR,
    YN_LIT_STR,
    YN_LIT_BOOL,
    YN_LIT_NIL,
    YN_IDENT,
    YN_THIS,
    YN_PLACE,
    YN_DOLLAR,
    YN_UNARY,
    YN_BINARY,
    YN_TERNARY,
    YN_CALL,
    YN_CAST,
    YN_INDEX,
    YN_MEMBER,
    YN_ARRAY_LIT,
    YN_STRUCT_LIT,
    YN_NEW,
    YN_SIZEOF,
    YN_NAMED
} yy_kind;

enum {
    YY_F_CONST = 1u,
    YY_F_EXPR_LIKE = 2u,
    YY_F_DYNAMIC = 4u,
    YY_F_EMPTY_CHAR = 8u,
    YY_F_DOLLAR_COUNT = 16u,
    YY_F_DEFAULT_ARM = 32u,
    YY_F_HAS_DECL = 64u,
    YY_F_PLACE = 128u,
    YY_F_REL_DOT = 256u,
    YY_F_REL_DOTDOT = 512u,
    YY_F_QUOTED_PATH = 1024u
};

struct yy_node {
    uint16_t kind;
    uint16_t flags;
    uint32_t line;
    uint32_t col;
    int32_t op;
    yy_node *a;
    yy_node *b;
    yy_node *c;
    yy_node *d;
    yy_node *next;
    const char *text;
    size_t text_len;
    uint64_t uval;
    int has_uval;
};

#endif
