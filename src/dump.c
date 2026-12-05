#include "ast.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    char *data;
    size_t len;
    size_t cap;
} buf;

static void buf_grow(buf *b, size_t need) {
    size_t ncap;
    char *p;
    if (b->len + need + 1 <= b->cap) {
        return;
    }
    ncap = b->cap ? b->cap : 256;
    while (b->len + need + 1 > ncap) {
        ncap *= 2;
    }
    p = (char *)realloc(b->data, ncap);
    if (!p) {
        return;
    }
    b->data = p;
    b->cap = ncap;
}

static void buf_add(buf *b, const char *s, size_t n) {
    buf_grow(b, n);
    if (!b->data || b->len + n + 1 > b->cap) {
        return;
    }
    memcpy(b->data + b->len, s, n);
    b->len += n;
    b->data[b->len] = '\0';
}

static void buf_cstr(buf *b, const char *s) {
    if (!s) {
        s = "";
    }
    buf_add(b, s, strlen(s));
}

static void buf_indent(buf *b, int n) {
    int i;
    for (i = 0; i < n; i++) {
        buf_cstr(b, "  ");
    }
}

static void dump_str(buf *b, const char *s, size_t n) {
    size_t i;
    buf_cstr(b, "\"");
    for (i = 0; i < n; i++) {
        unsigned char c = (unsigned char)s[i];
        char tmp[8];
        if (c == '"' || c == '\\') {
            tmp[0] = '\\';
            tmp[1] = (char)c;
            buf_add(b, tmp, 2);
        } else if (c == '\n') {
            buf_cstr(b, "\\n");
        } else if (c == '\r') {
            buf_cstr(b, "\\r");
        } else if (c == '\t') {
            buf_cstr(b, "\\t");
        } else if (c < 0x20 || c == 0x7f) {
            snprintf(tmp, sizeof(tmp), "\\x%02X", c);
            buf_cstr(b, tmp);
        } else {
            buf_add(b, (const char *)&c, 1);
        }
    }
    buf_cstr(b, "\"");
}

static void dump_node(buf *b, const yy_node *n, int ind);

static void dump_list(buf *b, const yy_node *n, int ind) {
    for (; n; n = n->next) {
        dump_node(b, n, ind);
    }
}

static void open_tag(buf *b, int ind, const char *tag) {
    buf_indent(b, ind);
    buf_cstr(b, "(");
    buf_cstr(b, tag);
}

static void dump_type(buf *b, const yy_node *n, int ind) {
    dump_node(b, n, ind);
}

static void dump_node(buf *b, const yy_node *n, int ind) {
    if (!n) {
        buf_indent(b, ind);
        buf_cstr(b, "()\n");
        return;
    }
    switch (n->kind) {
    case YN_MODULE:
        open_tag(b, ind, "module");
        buf_cstr(b, "\n");
        dump_list(b, n->a, ind + 1);
        buf_indent(b, ind);
        buf_cstr(b, ")\n");
        return;
    case YN_IMPORT:
        open_tag(b, ind, "import");
        buf_cstr(b, " ");
        dump_str(b, n->text ? n->text : "", n->text_len);
        if (n->flags & YY_F_REL_DOT) {
            buf_cstr(b, " rel");
        }
        if (n->flags & YY_F_REL_DOTDOT) {
            buf_cstr(b, " rel-parent");
        }
        if (n->a) {
            buf_cstr(b, " as ");
            buf_add(b, n->a->text ? n->a->text : "", n->a->text_len);
        }
        buf_cstr(b, ")\n");
        return;
    case YN_USING:
        open_tag(b, ind, "using");
        buf_cstr(b, " ");
        buf_add(b, n->text ? n->text : "", n->text_len);
        buf_cstr(b, "\n");
        dump_type(b, n->a, ind + 1);
        buf_indent(b, ind);
        buf_cstr(b, ")\n");
        return;
    case YN_STRUCT_DEF:
    case YN_CLASS_DEF:
        open_tag(b, ind, n->kind == YN_STRUCT_DEF ? "struct" : "class");
        buf_cstr(b, " ");
        buf_add(b, n->text ? n->text : "?", n->text_len);
        buf_cstr(b, "\n");
        dump_list(b, n->a, ind + 1);
        buf_indent(b, ind);
        buf_cstr(b, ")\n");
        return;
    case YN_FIELD:
        open_tag(b, ind, "field");
        buf_cstr(b, " ");
        buf_add(b, n->text ? n->text : "?", n->text_len);
        buf_cstr(b, "\n");
        dump_type(b, n->a, ind + 1);
        if (n->b) {
            buf_indent(b, ind + 1);
            buf_cstr(b, "(init\n");
            dump_node(b, n->b, ind + 2);
            buf_indent(b, ind + 1);
            buf_cstr(b, ")\n");
        }
        buf_indent(b, ind);
        buf_cstr(b, ")\n");
        return;
    case YN_FN_DEF:
        open_tag(b, ind, "fn");
        buf_cstr(b, " ");
        buf_add(b, n->text ? n->text : "?", n->text_len);
        buf_cstr(b, "\n");
        buf_indent(b, ind + 1);
        buf_cstr(b, "(params\n");
        dump_list(b, n->a, ind + 2);
        buf_indent(b, ind + 1);
        buf_cstr(b, ")\n");
        if (n->b) {
            buf_indent(b, ind + 1);
            buf_cstr(b, "(result\n");
            dump_type(b, n->b, ind + 2);
            buf_indent(b, ind + 1);
            buf_cstr(b, ")\n");
        }
        dump_node(b, n->c, ind + 1);
        buf_indent(b, ind);
        buf_cstr(b, ")\n");
        return;
    case YN_DTOR:
        open_tag(b, ind, "dtor");
        buf_cstr(b, " ");
        buf_add(b, n->text ? n->text : "?", n->text_len);
        buf_cstr(b, "\n");
        dump_node(b, n->a, ind + 1);
        buf_indent(b, ind);
        buf_cstr(b, ")\n");
        return;
    case YN_PARAM:
        open_tag(b, ind, "param");
        if (n->flags & YY_F_CONST) {
            buf_cstr(b, " const");
        }
        if (n->flags & YY_F_PLACE) {
            buf_cstr(b, " _");
        } else {
            buf_cstr(b, " ");
            buf_add(b, n->text ? n->text : "?", n->text_len);
        }
        buf_cstr(b, "\n");
        dump_type(b, n->a, ind + 1);
        if (n->b) {
            buf_indent(b, ind + 1);
            buf_cstr(b, "(default\n");
            dump_node(b, n->b, ind + 2);
            buf_indent(b, ind + 1);
            buf_cstr(b, ")\n");
        }
        buf_indent(b, ind);
        buf_cstr(b, ")\n");
        return;
    case YN_VAR:
        open_tag(b, ind, "var");
        if (n->flags & YY_F_CONST) {
            buf_cstr(b, " const");
        }
        buf_cstr(b, " ");
        buf_add(b, n->text ? n->text : "?", n->text_len);
        buf_cstr(b, "\n");
        dump_type(b, n->a, ind + 1);
        if (n->b) {
            buf_indent(b, ind + 1);
            buf_cstr(b, "(init\n");
            dump_node(b, n->b, ind + 2);
            buf_indent(b, ind + 1);
            buf_cstr(b, ")\n");
        }
        buf_indent(b, ind);
        buf_cstr(b, ")\n");
        return;
    case YN_BLOCK:
        open_tag(b, ind, "block");
        buf_cstr(b, "\n");
        dump_list(b, n->a, ind + 1);
        buf_indent(b, ind);
        buf_cstr(b, ")\n");
        return;
    case YN_EMPTY:
        buf_indent(b, ind);
        buf_cstr(b, "(empty)\n");
        return;
    case YN_IF:
        open_tag(b, ind, "if");
        buf_cstr(b, "\n");
        dump_node(b, n->a, ind + 1);
        dump_node(b, n->b, ind + 1);
        if (n->c) {
            buf_indent(b, ind + 1);
            buf_cstr(b, "(else\n");
            dump_node(b, n->c, ind + 2);
            buf_indent(b, ind + 1);
            buf_cstr(b, ")\n");
        }
        buf_indent(b, ind);
        buf_cstr(b, ")\n");
        return;
    case YN_WHILE:
        open_tag(b, ind, "while");
        buf_cstr(b, "\n");
        dump_node(b, n->a, ind + 1);
        dump_node(b, n->b, ind + 1);
        buf_indent(b, ind);
        buf_cstr(b, ")\n");
        return;
    case YN_FOR:
        open_tag(b, ind, "for");
        buf_cstr(b, "\n");
        dump_node(b, n->a, ind + 1);
        dump_node(b, n->b, ind + 1);
        dump_node(b, n->c, ind + 1);
        dump_node(b, n->d, ind + 1);
        buf_indent(b, ind);
        buf_cstr(b, ")\n");
        return;
    case YN_FOR_IN:
        open_tag(b, ind, "for-in");
        if (n->flags & YY_F_HAS_DECL) {
            buf_cstr(b, " decl");
        }
        if (n->flags & YY_F_PLACE) {
            buf_cstr(b, " _");
        } else if (n->text) {
            buf_cstr(b, " ");
            buf_add(b, n->text, n->text_len);
        }
        buf_cstr(b, "\n");
        if (n->a) {
            dump_type(b, n->a, ind + 1);
        }
        dump_node(b, n->b, ind + 1);
        dump_node(b, n->c, ind + 1);
        buf_indent(b, ind);
        buf_cstr(b, ")\n");
        return;
    case YN_SWITCH:
        open_tag(b, ind, "switch");
        buf_cstr(b, "\n");
        dump_node(b, n->a, ind + 1);
        dump_list(b, n->b, ind + 1);
        buf_indent(b, ind);
        buf_cstr(b, ")\n");
        return;
    case YN_CASE:
        open_tag(b, ind, (n->flags & YY_F_DEFAULT_ARM) ? "default" : "case");
        buf_cstr(b, "\n");
        dump_list(b, n->a, ind + 1);
        dump_node(b, n->b, ind + 1);
        buf_indent(b, ind);
        buf_cstr(b, ")\n");
        return;
    case YN_BREAK:
        buf_indent(b, ind);
        buf_cstr(b, "(break)\n");
        return;
    case YN_CONTINUE:
        buf_indent(b, ind);
        buf_cstr(b, "(continue)\n");
        return;
    case YN_RETURN:
        open_tag(b, ind, "return");
        buf_cstr(b, "\n");
        dump_list(b, n->a, ind + 1);
        buf_indent(b, ind);
        buf_cstr(b, ")\n");
        return;
    case YN_ASSIGN:
        open_tag(b, ind, "assign");
        buf_cstr(b, " ");
        buf_cstr(b, yy_tok_name(n->op));
        buf_cstr(b, "\n");
        buf_indent(b, ind + 1);
        buf_cstr(b, "(lhs\n");
        dump_list(b, n->a, ind + 2);
        buf_indent(b, ind + 1);
        buf_cstr(b, ")\n");
        buf_indent(b, ind + 1);
        buf_cstr(b, "(rhs\n");
        dump_list(b, n->b, ind + 2);
        buf_indent(b, ind + 1);
        buf_cstr(b, ")\n");
        buf_indent(b, ind);
        buf_cstr(b, ")\n");
        return;
    case YN_EXPR_STMT:
        open_tag(b, ind, "expr");
        buf_cstr(b, "\n");
        dump_node(b, n->a, ind + 1);
        buf_indent(b, ind);
        buf_cstr(b, ")\n");
        return;
    case YN_TY_BUILTIN:
        buf_indent(b, ind);
        buf_cstr(b, "(builtin ");
        buf_cstr(b, n->text ? n->text : "?");
        buf_cstr(b, ")\n");
        return;
    case YN_TY_NAME:
        open_tag(b, ind, "type-name");
        {
            const yy_node *id;
            for (id = n->a; id; id = id->next) {
                buf_cstr(b, " ");
                buf_add(b, id->text ? id->text : "?", id->text_len);
            }
        }
        buf_cstr(b, ")\n");
        return;
    case YN_TY_FN:
        open_tag(b, ind, "fn-type");
        buf_cstr(b, "\n");
        dump_list(b, n->a, ind + 1);
        if (n->b) {
            buf_indent(b, ind + 1);
            buf_cstr(b, "(result\n");
            dump_type(b, n->b, ind + 2);
            buf_indent(b, ind + 1);
            buf_cstr(b, ")\n");
        }
        buf_indent(b, ind);
        buf_cstr(b, ")\n");
        return;
    case YN_TY_ARRAY:
        open_tag(b, ind, "array");
        if (n->flags & YY_F_DYNAMIC) {
            buf_cstr(b, " dyn");
        }
        buf_cstr(b, "\n");
        dump_type(b, n->a, ind + 1);
        if (n->b) {
            dump_node(b, n->b, ind + 1);
        }
        buf_indent(b, ind);
        buf_cstr(b, ")\n");
        return;
    case YN_TY_GROUP:
        open_tag(b, ind, "group");
        buf_cstr(b, "\n");
        dump_type(b, n->a, ind + 1);
        buf_indent(b, ind);
        buf_cstr(b, ")\n");
        return;
    case YN_TY_RESULTS:
        open_tag(b, ind, "results");
        buf_cstr(b, "\n");
        dump_list(b, n->a, ind + 1);
        buf_indent(b, ind);
        buf_cstr(b, ")\n");
        return;
    case YN_LIT_INT: {
        char tmp[32];
        buf_indent(b, ind);
        snprintf(tmp, sizeof(tmp), "(int %d ", n->op);
        buf_cstr(b, tmp);
        buf_add(b, n->text ? n->text : "0", n->text_len);
        buf_cstr(b, ")\n");
        return;
    }
    case YN_LIT_FLOAT: {
        char tmp[32];
        buf_indent(b, ind);
        snprintf(tmp, sizeof(tmp), "(float %d ", n->op);
        buf_cstr(b, tmp);
        dump_str(b, n->text ? n->text : "", n->text_len);
        buf_cstr(b, ")\n");
        return;
    }
    case YN_LIT_CHAR: {
        char tmp[64];
        buf_indent(b, ind);
        if (n->flags & YY_F_EMPTY_CHAR) {
            buf_cstr(b, "(char empty)\n");
        } else {
            snprintf(tmp, sizeof(tmp), "(char U+%04X)\n", (unsigned)n->uval);
            buf_cstr(b, tmp);
        }
        return;
    }
    case YN_LIT_STR:
        buf_indent(b, ind);
        buf_cstr(b, "(string ");
        dump_str(b, n->text ? n->text : "", n->text_len);
        buf_cstr(b, ")\n");
        return;
    case YN_LIT_BOOL:
        buf_indent(b, ind);
        buf_cstr(b, n->op ? "(bool true)\n" : "(bool false)\n");
        return;
    case YN_LIT_NIL:
        buf_indent(b, ind);
        buf_cstr(b, "(nil)\n");
        return;
    case YN_IDENT:
        buf_indent(b, ind);
        buf_cstr(b, "(ident ");
        buf_add(b, n->text ? n->text : "?", n->text_len);
        buf_cstr(b, ")\n");
        return;
    case YN_THIS:
        buf_indent(b, ind);
        buf_cstr(b, "(this)\n");
        return;
    case YN_PLACE:
        buf_indent(b, ind);
        buf_cstr(b, "(place)\n");
        return;
    case YN_DOLLAR:
        buf_indent(b, ind);
        if (n->flags & YY_F_DOLLAR_COUNT) {
            buf_cstr(b, "(dollar-count)\n");
        } else {
            buf_cstr(b, "(dollar ");
            buf_add(b, n->text ? n->text : "?", n->text_len);
            buf_cstr(b, ")\n");
        }
        return;
    case YN_UNARY:
        open_tag(b, ind, "unary");
        buf_cstr(b, " ");
        buf_cstr(b, yy_tok_name(n->op));
        buf_cstr(b, "\n");
        dump_node(b, n->a, ind + 1);
        buf_indent(b, ind);
        buf_cstr(b, ")\n");
        return;
    case YN_BINARY:
        open_tag(b, ind, "binary");
        buf_cstr(b, " ");
        buf_cstr(b, yy_tok_name(n->op));
        buf_cstr(b, "\n");
        dump_node(b, n->a, ind + 1);
        dump_node(b, n->b, ind + 1);
        buf_indent(b, ind);
        buf_cstr(b, ")\n");
        return;
    case YN_TERNARY:
        open_tag(b, ind, "ternary");
        buf_cstr(b, "\n");
        dump_node(b, n->a, ind + 1);
        dump_node(b, n->b, ind + 1);
        dump_node(b, n->c, ind + 1);
        buf_indent(b, ind);
        buf_cstr(b, ")\n");
        return;
    case YN_CALL:
        open_tag(b, ind, "call");
        buf_cstr(b, "\n");
        dump_node(b, n->a, ind + 1);
        dump_list(b, n->b, ind + 1);
        buf_indent(b, ind);
        buf_cstr(b, ")\n");
        return;
    case YN_CAST:
        open_tag(b, ind, "cast");
        buf_cstr(b, "\n");
        dump_type(b, n->a, ind + 1);
        dump_node(b, n->b, ind + 1);
        buf_indent(b, ind);
        buf_cstr(b, ")\n");
        return;
    case YN_INDEX:
        open_tag(b, ind, "index");
        buf_cstr(b, "\n");
        dump_node(b, n->a, ind + 1);
        dump_node(b, n->b, ind + 1);
        buf_indent(b, ind);
        buf_cstr(b, ")\n");
        return;
    case YN_MEMBER:
        open_tag(b, ind, "member");
        buf_cstr(b, " ");
        buf_add(b, n->text ? n->text : "?", n->text_len);
        buf_cstr(b, "\n");
        dump_node(b, n->a, ind + 1);
        buf_indent(b, ind);
        buf_cstr(b, ")\n");
        return;
    case YN_ARRAY_LIT:
        open_tag(b, ind, "array-lit");
        buf_cstr(b, "\n");
        dump_list(b, n->a, ind + 1);
        buf_indent(b, ind);
        buf_cstr(b, ")\n");
        return;
    case YN_STRUCT_LIT:
        open_tag(b, ind, "struct-lit");
        buf_cstr(b, "\n");
        dump_node(b, n->a, ind + 1);
        dump_list(b, n->b, ind + 1);
        buf_indent(b, ind);
        buf_cstr(b, ")\n");
        return;
    case YN_NEW:
        open_tag(b, ind, "new");
        buf_cstr(b, "\n");
        if (n->a) {
            dump_node(b, n->a, ind + 1);
        }
        dump_list(b, n->b, ind + 1);
        buf_indent(b, ind);
        buf_cstr(b, ")\n");
        return;
    case YN_SIZEOF:
        open_tag(b, ind, "sizeof");
        buf_cstr(b, "\n");
        dump_type(b, n->a, ind + 1);
        buf_indent(b, ind);
        buf_cstr(b, ")\n");
        return;
    case YN_NAMED:
        open_tag(b, ind, "named");
        buf_cstr(b, " ");
        buf_add(b, n->text ? n->text : "?", n->text_len);
        buf_cstr(b, "\n");
        dump_node(b, n->a, ind + 1);
        buf_indent(b, ind);
        buf_cstr(b, ")\n");
        return;
    default:
        buf_indent(b, ind);
        buf_cstr(b, "(unknown)\n");
        return;
    }
}

char *yy_dump(const yy_node *n) {
    buf b;
    memset(&b, 0, sizeof(b));
    if (!n) {
        return NULL;
    }
    dump_node(&b, n, 0);
    if (!b.data) {
        b.data = (char *)malloc(1);
        if (b.data) {
            b.data[0] = '\0';
        }
    }
    return b.data;
}
