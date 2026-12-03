#include "arena.h"
#include "ast.h"
#include "lexer.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/*
 * What this parser accepts
 * ------------------------
 * A y0 module: imports, using-aliases, struct and class definitions (fields,
 * methods, nested types, one destructor on a class), functions, and the
 * statements in NFR-Y0 section 8. Expressions follow the precedence table in
 * section 9. Types follow section 5. `$0`, `$n`, and `$#` are parsed; inside
 * a function, `$n` past the formal count is an error. `$*`, a leading zero
 * on `$n` (`$01`), `->`, `++`, and `--` are errors.
 *
 * Newline rule (section 8): a newline ends a statement, field, or using that
 * is already complete. It is whitespace where a token is still required, and
 * inside (), [], or a struct/array literal that has not closed. `else` is
 * part of the if only when it is the next token after the then-branch; a
 * newline after `}` ends that if. A completed statement may also stop at
 * `}` or EOF, the same way it stops at end of file.
 *
 * Deferred (not diagnosed here)
 * -----------------------------
 * Name resolution and definition-before-use, overload resolution, whether a
 * named `foo(x)` is a call or a cast, implicit conversions, preferred literal
 * types, constant folding, array-length checks, reachability, switch subject
 * types, import lookup, export and field-chain rules, assignment through a
 * const name, and every runtime rule. y1 (`extern`, `tie`, anonymous class)
 * is out of scope; those words are reserved. Anything NFR-Y0 marks 尚未规定
 * is left alone.
 */

enum { SC_FUNC = 1, SC_STRUCT = 2, SC_CLASS = 3 };
enum { TY_FULL = 0, TY_DECL = 1, TY_CAST = 2 };

typedef struct checkpoint {
    size_t i;
    int nerrors;
    yy_error *last;
    int paren;
    int bracket;
    int lit_brace;
} checkpoint;

typedef struct parser {
    const char *filename;
    yy_arena *arena;
    yy_token *toks;
    size_t ntoks;
    size_t i;
    int paren;
    int bracket;
    int lit_brace;
    int in_body;
    uint32_t param_count;
    int loop_depth;
    int scope[64];
    int scope_n;
    yy_error *err_head;
    yy_error **err_tail;
    yy_error *last_err;
    int nerrors;
} parser;

static yy_token *cur(parser *p) {
    if (p->i >= p->ntoks) {
        return &p->toks[p->ntoks - 1];
    }
    return &p->toks[p->i];
}

static int peek(parser *p) {
    return cur(p)->kind;
}

static int nl_is_space(const parser *p) {
    return p->paren > 0 || p->bracket > 0 || p->lit_brace > 0;
}

static void skip_nl(parser *p) {
    while (peek(p) == YY_NEWLINE) {
        p->i++;
    }
}

static void soften(parser *p) {
    if (nl_is_space(p)) {
        skip_nl(p);
    }
}

static int nl_breaks(const parser *p) {
    return !nl_is_space(p) && p->i < p->ntoks && p->toks[p->i].kind == YY_NEWLINE;
}

static void advance(parser *p) {
    int k;
    if (p->i >= p->ntoks) {
        return;
    }
    k = p->toks[p->i].kind;
    if (k == YY_EOF) {
        return;
    }
    if (k == YY_LPAREN) {
        p->paren++;
    } else if (k == YY_RPAREN) {
        if (p->paren) {
            p->paren--;
        }
    } else if (k == YY_LBRACK) {
        p->bracket++;
    } else if (k == YY_RBRACK) {
        if (p->bracket) {
            p->bracket--;
        }
    }
    p->i++;
}

static void error_at(parser *p, uint32_t line, uint32_t col, const char *fmt, ...) {
    char buf[512];
    va_list ap;
    yy_error *e;
    if (p->nerrors > 48) {
        return;
    }
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    e = (yy_error *)yy_arena_alloc(p->arena, sizeof(*e), 8);
    if (!e) {
        return;
    }
    e->line = line;
    e->col = col;
    e->message = yy_arena_cstr(p->arena, buf);
    e->next = NULL;
    *p->err_tail = e;
    p->err_tail = &e->next;
    p->last_err = e;
    p->nerrors++;
}

static void error_here(parser *p, const char *fmt, ...) {
    char buf[512];
    va_list ap;
    yy_token *t = cur(p);
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    error_at(p, t->line, t->col, "%s", buf);
}

static checkpoint save_cp(parser *p) {
    checkpoint c;
    c.i = p->i;
    c.nerrors = p->nerrors;
    c.last = p->last_err;
    c.paren = p->paren;
    c.bracket = p->bracket;
    c.lit_brace = p->lit_brace;
    return c;
}

static void restore_cp(parser *p, checkpoint c) {
    p->i = c.i;
    p->paren = c.paren;
    p->bracket = c.bracket;
    p->lit_brace = c.lit_brace;
    p->nerrors = c.nerrors;
    if (!c.last) {
        p->err_head = NULL;
        p->err_tail = &p->err_head;
        p->last_err = NULL;
    } else {
        c.last->next = NULL;
        p->err_tail = &c.last->next;
        p->last_err = c.last;
    }
}

static yy_node *mk(parser *p, int kind, uint32_t line, uint32_t col) {
    yy_node *n = (yy_node *)yy_arena_alloc(p->arena, sizeof(*n), 8);
    if (!n) {
        return NULL;
    }
    memset(n, 0, sizeof(*n));
    n->kind = (uint16_t)kind;
    n->line = line;
    n->col = col;
    return n;
}

static yy_node *mk_here(parser *p, int kind) {
    yy_token *t = cur(p);
    return mk(p, kind, t->line, t->col);
}

static void add_list(yy_node **head, yy_node **tail, yy_node *n) {
    if (!n) {
        return;
    }
    n->next = NULL;
    if (!*head) {
        *head = *tail = n;
    } else {
        (*tail)->next = n;
        *tail = n;
    }
}

static int expect(parser *p, int kind, const char *what) {
    skip_nl(p);
    if (peek(p) == kind) {
        advance(p);
        return 1;
    }
    error_here(p, "expected %s", what);
    return 0;
}

static int is_builtin_tok(int k) {
    switch (k) {
    case YY_BOOL_KW:
    case YY_CHAR_KW:
    case YY_STR_KW:
    case YY_I8:
    case YY_I16:
    case YY_I32:
    case YY_I64:
    case YY_I128:
    case YY_I256:
    case YY_U8:
    case YY_U16:
    case YY_U32:
    case YY_U64:
    case YY_U128:
    case YY_U256:
    case YY_F32_KW:
    case YY_F64_KW:
        return 1;
    default:
        return 0;
    }
}

static const char *builtin_spell(int k) {
    switch (k) {
    case YY_BOOL_KW: return "bool";
    case YY_CHAR_KW: return "char";
    case YY_STR_KW: return "str";
    case YY_I8: return "i8";
    case YY_I16: return "i16";
    case YY_I32: return "i32";
    case YY_I64: return "i64";
    case YY_I128: return "i128";
    case YY_I256: return "i256";
    case YY_U8: return "u8";
    case YY_U16: return "u16";
    case YY_U32: return "u32";
    case YY_U64: return "u64";
    case YY_U128: return "u128";
    case YY_U256: return "u256";
    case YY_F32_KW: return "f32";
    case YY_F64_KW: return "f64";
    default: return "?";
    }
}

static int type_start(int k) {
    return is_builtin_tok(k) || k == YY_IDENT || k == YY_FN || k == YY_LPAREN;
}

static int expr_can_start(int k) {
    if (is_builtin_tok(k)) {
        return 1;
    }
    switch (k) {
    case YY_IDENT:
    case YY_INT:
    case YY_FLOAT:
    case YY_CHAR:
    case YY_STRING:
    case YY_TRUE:
    case YY_FALSE:
    case YY_NIL:
    case YY_THIS:
    case YY_PLACE:
    case YY_DOLLAR:
    case YY_DOLLAR_COUNT:
    case YY_NEW:
    case YY_SIZEOF:
    case YY_LPAREN:
    case YY_LBRACK:
    case YY_FN:
    case YY_PLUS:
    case YY_MINUS:
    case YY_BANG:
    case YY_TILDE:
        return 1;
    default:
        return 0;
    }
}

static int is_assign_op(int k) {
    switch (k) {
    case YY_EQ:
    case YY_PLUS_EQ:
    case YY_MINUS_EQ:
    case YY_STAR_EQ:
    case YY_SLASH_EQ:
    case YY_PERCENT_EQ:
    case YY_LT_LT_EQ:
    case YY_GT_GT_EQ:
    case YY_AMP_EQ:
    case YY_PIPE_EQ:
    case YY_CARET_EQ:
        return 1;
    default:
        return 0;
    }
}

static int bin_prec(int k) {
    switch (k) {
    case YY_STAR:
    case YY_SLASH:
    case YY_PERCENT:
        return 11;
    case YY_PLUS:
    case YY_MINUS:
        return 10;
    case YY_LT_LT:
    case YY_GT_GT:
        return 9;
    case YY_LT:
    case YY_GT:
    case YY_LT_EQ:
    case YY_GT_EQ:
        return 8;
    case YY_EQ_EQ:
    case YY_BANG_EQ:
        return 7;
    case YY_AMP:
        return 6;
    case YY_CARET:
        return 5;
    case YY_PIPE:
        return 4;
    case YY_AMP_AMP:
        return 3;
    case YY_PIPE_PIPE:
        return 2;
    default:
        return -1;
    }
}

static void push_scope(parser *p, int sc) {
    if (p->scope_n >= 64) {
        error_here(p, "nesting is too deep");
        return;
    }
    p->scope[p->scope_n++] = sc;
}

static void pop_scope(parser *p) {
    if (p->scope_n > 0) {
        p->scope_n--;
    }
}

static int in_func(const parser *p) {
    int i;
    for (i = 0; i < p->scope_n; i++) {
        if (p->scope[i] == SC_FUNC) {
            return 1;
        }
    }
    return 0;
}

static int in_method(const parser *p) {
    int i;
    int saw_func = 0;
    for (i = p->scope_n - 1; i >= 0; i--) {
        if (p->scope[i] == SC_FUNC) {
            saw_func = 1;
            continue;
        }
        if (saw_func && (p->scope[i] == SC_CLASS || p->scope[i] == SC_STRUCT)) {
            return 1;
        }
    }
    return 0;
}

/* Lexer already diagnosed these. Consume them so the parser does not pile on. */
static int is_diagnosed(int k) {
    return k == YY_ERROR || k == YY_ARROW || k == YY_PLUS_PLUS || k == YY_MINUS_MINUS;
}

static int skip_diagnosed(parser *p) {
    int n = 0;
    while (is_diagnosed(peek(p))) {
        advance(p);
        n++;
    }
    return n;
}

static int banned_op(parser *p) {
    if (is_diagnosed(peek(p))) {
        advance(p);
        return 1;
    }
    return 0;
}

static yy_node *parse_type(parser *p, int mode);
static yy_node *parse_expr(parser *p);
static yy_node *parse_prec(parser *p, int min_prec);
static yy_node *parse_block(parser *p);
static yy_node *parse_var_decl(parser *p, int terminate);
static yy_node *parse_expr_or_assign(parser *p, int terminate);
static yy_node *parse_function(parser *p);
static yy_node *parse_struct(parser *p);
static yy_node *parse_class(parser *p);

static void reject_value(parser *p, yy_node *n);

static void reject_list(parser *p, yy_node *n) {
    for (; n; n = n->next) {
        reject_value(p, n);
    }
}

static void reject_value(parser *p, yy_node *n) {
    if (!n) {
        return;
    }
    switch (n->kind) {
    case YN_PLACE:
        error_at(p, n->line, n->col, "placeholder '_' cannot be read");
        return;
    case YN_UNARY:
        reject_value(p, n->a);
        return;
    case YN_BINARY:
        reject_value(p, n->a);
        reject_value(p, n->b);
        return;
    case YN_TERNARY:
        reject_value(p, n->a);
        reject_value(p, n->b);
        reject_value(p, n->c);
        return;
    case YN_CALL:
        reject_value(p, n->a);
        reject_list(p, n->b);
        return;
    case YN_CAST:
        reject_value(p, n->b);
        return;
    case YN_INDEX:
        reject_value(p, n->a);
        reject_value(p, n->b);
        return;
    case YN_MEMBER:
        reject_value(p, n->a);
        return;
    case YN_ARRAY_LIT:
        reject_list(p, n->a);
        return;
    case YN_STRUCT_LIT:
    case YN_NEW:
        for (n = n->b; n; n = n->next) {
            reject_value(p, n->a);
        }
        return;
    case YN_NAMED:
        reject_value(p, n->a);
        return;
    default:
        return;
    }
}

static void check_lhs(parser *p, yy_node *n) {
    if (!n) {
        return;
    }
    if (n->kind == YN_PLACE) {
        return;
    }
    if (n->kind == YN_DOLLAR) {
        error_at(p, n->line, n->col, "system variable is read-only");
        return;
    }
    reject_value(p, n);
}

static int looks_like_multi_results(parser *p) {
    checkpoint c;
    yy_node *t;
    int multi = 0;
    if (peek(p) != YY_LPAREN) {
        return 0;
    }
    c = save_cp(p);
    advance(p);
    skip_nl(p);
    if (!type_start(peek(p))) {
        restore_cp(p, c);
        return 0;
    }
    t = parse_type(p, TY_FULL);
    soften(p);
    if (t && peek(p) == YY_COMMA) {
        multi = 1;
    }
    restore_cp(p, c);
    return multi;
}

static int ident_is_result_type(parser *p) {
    checkpoint c;
    yy_node *t;
    int yes = 0;
    if (peek(p) != YY_IDENT) {
        return 0;
    }
    c = save_cp(p);
    t = parse_type(p, TY_FULL);
    if (t && p->nerrors == c.nerrors) {
        soften(p);
        if (!nl_breaks(p) && peek(p) == YY_IDENT) {
            yes = 1;
        }
    }
    restore_cp(p, c);
    return yes;
}

static yy_node *parse_paren_results(parser *p) {
    yy_node *n = mk_here(p, YN_TY_RESULTS);
    yy_node *head = NULL;
    yy_node *tail = NULL;
    int count = 0;
    yy_token *start = cur(p);
    if (!expect(p, YY_LPAREN, "'('")) {
        return n;
    }
    skip_nl(p);
    if (peek(p) == YY_RPAREN) {
        error_at(p, start->line, start->col, "empty '()' is not a result type");
        advance(p);
        return n;
    }
    for (;;) {
        yy_node *t;
        skip_nl(p);
        if (peek(p) == YY_RPAREN) {
            break;
        }
        t = parse_type(p, TY_FULL);
        add_list(&head, &tail, t);
        count++;
        soften(p);
        if (peek(p) == YY_COMMA) {
            advance(p);
            continue;
        }
        break;
    }
    expect(p, YY_RPAREN, "')'");
    if (count < 2) {
        error_at(p, start->line, start->col,
                 "a single result is not written in parentheses");
    }
    if (n) {
        n->a = head;
    }
    return n;
}

static yy_node *parse_fn_results(parser *p, int mode) {
    skip_nl(p);
    skip_diagnosed(p);
    if (mode == TY_CAST && peek(p) == YY_LPAREN && !looks_like_multi_results(p)) {
        return NULL;
    }
    if (mode == TY_DECL && peek(p) == YY_IDENT && !ident_is_result_type(p)) {
        return NULL;
    }
    if (peek(p) == YY_LPAREN) {
        return parse_paren_results(p);
    }
    if (type_start(peek(p))) {
        return parse_type(p, TY_FULL);
    }
    return NULL;
}

static yy_node *parse_qual_idents(parser *p) {
    yy_node *n;
    yy_node *head = NULL;
    yy_node *tail = NULL;
    yy_token *t;
    if (peek(p) != YY_IDENT) {
        error_here(p, "expected a name");
        return NULL;
    }
    t = cur(p);
    n = mk(p, YN_TY_NAME, t->line, t->col);
    for (;;) {
        yy_node *id;
        if (peek(p) != YY_IDENT) {
            error_here(p, "expected a name");
            break;
        }
        t = cur(p);
        id = mk(p, YN_IDENT, t->line, t->col);
        if (id) {
            id->text = t->text;
            id->text_len = t->text_len;
        }
        add_list(&head, &tail, id);
        advance(p);
        soften(p);
        if (nl_breaks(p) || peek(p) != YY_DOT) {
            break;
        }
        /* Peek past the dot: only continue when another identifier follows.
           `name.` at the end of a type is an error caught by the caller if
           a name is required; here a trailing dot is consumed and diagnosed. */
        advance(p);
        skip_nl(p);
        if (peek(p) != YY_IDENT) {
            error_here(p, "expected a name after '.'");
            break;
        }
    }
    if (n) {
        n->a = head;
        n->flags = (uint16_t)(n->flags | YY_F_EXPR_LIKE);
    }
    return n;
}

/* One `[` `]` or `[` expr `]`. The element type is filled in by parse_type
   so the leftmost suffix stays the outer dimension: i32[2][3] is 2 of i32[3]. */
static yy_node *parse_array_suffix(parser *p) {
    yy_node *n = mk_here(p, YN_TY_ARRAY);
    advance(p); /* [ */
    skip_nl(p);
    if (peek(p) == YY_RBRACK) {
        advance(p);
        if (n) {
            n->flags = (uint16_t)(n->flags | YY_F_DYNAMIC);
        }
        return n;
    }
    if (n) {
        n->b = parse_expr(p);
        reject_value(p, n->b);
    } else {
        reject_value(p, parse_expr(p));
    }
    expect(p, YY_RBRACK, "']'");
    return n;
}

static yy_node *parse_primary_type(parser *p, int mode) {
    int k;
    skip_nl(p);
    k = peek(p);
    if (k == YY_STAR) {
        error_here(p, "y0 has no pointer types");
        advance(p);
        return NULL;
    }
    if (banned_op(p)) {
        return NULL;
    }
    if (is_builtin_tok(k)) {
        yy_node *n = mk_here(p, YN_TY_BUILTIN);
        if (n) {
            n->text = builtin_spell(k);
            n->text_len = strlen(n->text);
            n->op = k;
        }
        advance(p);
        return n;
    }
    if (k == YY_IDENT) {
        return parse_qual_idents(p);
    }
    if (k == YY_FN) {
        yy_node *n = mk_here(p, YN_TY_FN);
        yy_node *head = NULL;
        yy_node *tail = NULL;
        advance(p);
        if (!expect(p, YY_LPAREN, "'('")) {
            return n;
        }
        skip_nl(p);
        if (peek(p) != YY_RPAREN) {
            for (;;) {
                yy_node *t;
                skip_nl(p);
                if (peek(p) == YY_RPAREN) {
                    break;
                }
                t = parse_type(p, TY_FULL);
                add_list(&head, &tail, t);
                soften(p);
                if (peek(p) == YY_COMMA) {
                    advance(p);
                    continue;
                }
                break;
            }
        }
        expect(p, YY_RPAREN, "')'");
        if (n) {
            n->a = head;
            n->b = parse_fn_results(p, mode);
        } else {
            parse_fn_results(p, mode);
        }
        return n;
    }
    if (k == YY_LPAREN) {
        yy_node *n = mk_here(p, YN_TY_GROUP);
        yy_node *inner;
        advance(p);
        inner = parse_type(p, TY_FULL);
        expect(p, YY_RPAREN, "')'");
        if (n) {
            n->a = inner;
            if (inner && (inner->flags & YY_F_EXPR_LIKE)) {
                n->flags = (uint16_t)(n->flags | YY_F_EXPR_LIKE);
            }
        }
        return n;
    }
    if (k == YY_CLASS || k == YY_STRUCT) {
        error_here(p, "expected a type name");
        return NULL;
    }
    error_here(p, "expected a type");
    return NULL;
}

static yy_node *parse_type(parser *p, int mode) {
    yy_node *t = parse_primary_type(p, mode);
    yy_node *suf[32];
    int nsuf = 0;
    int expr_like;
    int any_dyn = 0;
    int i;
    if (!t) {
        return NULL;
    }
    expr_like = (t->flags & YY_F_EXPR_LIKE) != 0;
    for (;;) {
        yy_node *s;
        if (expr_like && nl_breaks(p)) {
            break;
        }
        if (!expr_like) {
            skip_nl(p);
        } else {
            soften(p);
        }
        if (peek(p) != YY_LBRACK) {
            break;
        }
        s = parse_array_suffix(p);
        if (!s) {
            break;
        }
        if (nsuf < 32) {
            suf[nsuf++] = s;
        } else {
            error_here(p, "too many array dimensions");
        }
        if (s->flags & YY_F_DYNAMIC) {
            any_dyn = 1;
            expr_like = 0;
        }
    }
    /* Left suffix is the outer dimension. Wrap from the right. */
    for (i = nsuf - 1; i >= 0; i--) {
        suf[i]->a = t;
        t = suf[i];
    }
    if (t) {
        if (expr_like && !any_dyn) {
            t->flags = (uint16_t)(t->flags | YY_F_EXPR_LIKE);
        } else if (nsuf > 0) {
            t->flags = (uint16_t)(t->flags & ~YY_F_EXPR_LIKE);
        }
    }
    return t;
}

static int looks_like_var_decl(parser *p) {
    checkpoint c;
    yy_node *t;
    int yes = 0;
    int k = peek(p);
    if (k == YY_CONST) {
        return 1;
    }
    if (!type_start(k)) {
        return 0;
    }
    c = save_cp(p);
    t = parse_type(p, TY_DECL);
    if (t && p->nerrors == c.nerrors) {
        if ((t->flags & YY_F_EXPR_LIKE) && nl_breaks(p)) {
            yes = 0;
        } else {
            if (!(t->flags & YY_F_EXPR_LIKE) || nl_is_space(p)) {
                skip_nl(p);
            }
            if (peek(p) == YY_IDENT) {
                yes = 1;
            }
        }
    }
    restore_cp(p, c);
    return yes;
}

static yy_node *make_ident_here(parser *p) {
    yy_token *t = cur(p);
    yy_node *n = mk(p, YN_IDENT, t->line, t->col);
    if (n && t->kind == YY_IDENT) {
        n->text = t->text;
        n->text_len = t->text_len;
    }
    return n;
}

static yy_node *parse_field_inits(parser *p) {
    yy_node *head = NULL;
    yy_node *tail = NULL;
    skip_nl(p);
    if (peek(p) == YY_RPAREN || peek(p) == YY_RBRACE) {
        return NULL;
    }
    for (;;) {
        yy_node *f;
        yy_token *t;
        skip_nl(p);
        if (peek(p) == YY_RPAREN || peek(p) == YY_RBRACE || peek(p) == YY_EOF) {
            break;
        }
        if (peek(p) != YY_IDENT) {
            error_here(p, "expected a field name");
            break;
        }
        t = cur(p);
        f = mk(p, YN_NAMED, t->line, t->col);
        if (f) {
            f->text = t->text;
            f->text_len = t->text_len;
        }
        advance(p);
        if (!expect(p, YY_COLON, "':'")) {
            break;
        }
        if (f) {
            f->a = parse_expr(p);
            reject_value(p, f->a);
        } else {
            parse_expr(p);
        }
        add_list(&head, &tail, f);
        soften(p);
        if (peek(p) == YY_COMMA) {
            advance(p);
            continue;
        }
        break;
    }
    return head;
}

static int is_name_path(const yy_node *n) {
    if (!n) {
        return 0;
    }
    if (n->kind == YN_IDENT) {
        return 1;
    }
    if (n->kind == YN_MEMBER) {
        return is_name_path(n->a);
    }
    return 0;
}

static yy_node *parse_args(parser *p) {
    yy_node *head = NULL;
    yy_node *tail = NULL;
    advance(p); /* ( */
    skip_nl(p);
    if (peek(p) == YY_RPAREN) {
        advance(p);
        return NULL;
    }
    for (;;) {
        yy_node *a = parse_expr(p);
        reject_value(p, a);
        add_list(&head, &tail, a);
        soften(p);
        if (peek(p) == YY_COMMA) {
            advance(p);
            skip_nl(p);
            if (peek(p) == YY_RPAREN) {
                break;
            }
            continue;
        }
        break;
    }
    expect(p, YY_RPAREN, "')'");
    return head;
}

/* True when '(' opens a grouped type such as (i32) or (fn(i32)), not (expr). */
static int paren_is_type(parser *p, size_t idx) {
    int k;
    if (idx >= p->ntoks || p->toks[idx].kind != YY_LPAREN) {
        return 0;
    }
    idx++;
    while (idx < p->ntoks && p->toks[idx].kind == YY_NEWLINE) {
        idx++;
    }
    if (idx >= p->ntoks) {
        return 0;
    }
    k = p->toks[idx].kind;
    if (is_builtin_tok(k) || k == YY_FN) {
        return 1;
    }
    if (k == YY_LPAREN) {
        return paren_is_type(p, idx);
    }
    return 0;
}

static yy_node *parse_primary(parser *p) {
    int k;
    int skipped;
    soften(p);
    skip_nl(p);
    skipped = skip_diagnosed(p);
    k = peek(p);
    if (skipped && !expr_can_start(k)) {
        return NULL;
    }
    if (banned_op(p)) {
        return NULL;
    }
    if (k == YY_INT) {
        yy_token *t = cur(p);
        yy_node *n = mk(p, YN_LIT_INT, t->line, t->col);
        if (n) {
            n->text = t->text;
            n->text_len = t->text_len;
            n->op = t->aux;
        }
        advance(p);
        return n;
    }
    if (k == YY_FLOAT) {
        yy_token *t = cur(p);
        yy_node *n = mk(p, YN_LIT_FLOAT, t->line, t->col);
        if (n) {
            n->text = t->text;
            n->text_len = t->text_len;
            n->op = t->aux;
        }
        advance(p);
        return n;
    }
    if (k == YY_CHAR) {
        yy_token *t = cur(p);
        yy_node *n = mk(p, YN_LIT_CHAR, t->line, t->col);
        if (n) {
            n->uval = t->uval;
            n->has_uval = t->has_uval;
            if (t->aux) {
                n->flags = (uint16_t)(n->flags | YY_F_EMPTY_CHAR);
            }
        }
        advance(p);
        return n;
    }
    if (k == YY_STRING) {
        yy_token *t = cur(p);
        yy_node *n = mk(p, YN_LIT_STR, t->line, t->col);
        if (n) {
            n->text = t->text;
            n->text_len = t->text_len;
        }
        advance(p);
        return n;
    }
    if (k == YY_TRUE || k == YY_FALSE) {
        yy_node *n = mk_here(p, YN_LIT_BOOL);
        if (n) {
            n->op = k == YY_TRUE;
        }
        advance(p);
        return n;
    }
    if (k == YY_NIL) {
        yy_node *n = mk_here(p, YN_LIT_NIL);
        advance(p);
        return n;
    }
    if (k == YY_THIS) {
        yy_node *n = mk_here(p, YN_THIS);
        if (!in_method(p)) {
            error_here(p, "'this' is only valid inside a method or destructor");
        }
        advance(p);
        return n;
    }
    if (k == YY_PLACE) {
        yy_node *n = mk_here(p, YN_PLACE);
        advance(p);
        return n;
    }
    if (k == YY_DOLLAR || k == YY_DOLLAR_COUNT) {
        yy_token *t = cur(p);
        yy_node *n = mk(p, YN_DOLLAR, t->line, t->col);
        if (n) {
            n->text = t->text;
            n->text_len = t->text_len;
            n->uval = t->uval;
            n->has_uval = t->has_uval;
            if (k == YY_DOLLAR_COUNT) {
                n->flags = (uint16_t)(n->flags | YY_F_DOLLAR_COUNT);
            }
        }
        if (k == YY_DOLLAR && p->in_body) {
            if (!t->has_uval || t->uval > (uint64_t)p->param_count) {
                error_at(p, t->line, t->col,
                         "'$%.*s' is outside this function's parameters",
                         (int)t->text_len, t->text ? t->text : "");
            }
        }
        advance(p);
        return n;
    }
    if (k == YY_IDENT) {
        yy_node *n = make_ident_here(p);
        advance(p);
        return n;
    }
    if (k == YY_LBRACK) {
        yy_node *n = mk_here(p, YN_ARRAY_LIT);
        yy_node *head = NULL;
        yy_node *tail = NULL;
        advance(p); /* '[' ; bracket depth lets newlines stay inside the literal */
        skip_nl(p);
        if (peek(p) != YY_RBRACK) {
            for (;;) {
                yy_node *e = parse_expr(p);
                reject_value(p, e);
                add_list(&head, &tail, e);
                soften(p);
                if (peek(p) == YY_COMMA) {
                    advance(p);
                    skip_nl(p);
                    if (peek(p) == YY_RBRACK) {
                        break;
                    }
                    continue;
                }
                break;
            }
        }
        expect(p, YY_RBRACK, "']'");
        if (n) {
            n->a = head;
        }
        return n;
    }
    if (k == YY_NEW) {
        yy_node *n = mk_here(p, YN_NEW);
        advance(p);
        skip_nl(p);
        if (peek(p) == YY_IDENT) {
            if (n) {
                n->a = parse_qual_idents(p);
            } else {
                parse_qual_idents(p);
            }
        }
        if (!expect(p, YY_LPAREN, "'('")) {
            return n;
        }
        if (n) {
            n->b = parse_field_inits(p);
        } else {
            parse_field_inits(p);
        }
        expect(p, YY_RPAREN, "')'");
        return n;
    }
    if (k == YY_SIZEOF) {
        yy_node *n = mk_here(p, YN_SIZEOF);
        advance(p);
        if (!expect(p, YY_LPAREN, "'('")) {
            return n;
        }
        if (n) {
            n->a = parse_type(p, TY_FULL);
        } else {
            parse_type(p, TY_FULL);
        }
        expect(p, YY_RPAREN, "')'");
        return n;
    }
    if (is_builtin_tok(k) || k == YY_FN || (k == YY_LPAREN && paren_is_type(p, p->i))) {
        yy_node *ty = parse_type(p, TY_CAST);
        yy_node *n;
        soften(p);
        if (nl_breaks(p) || peek(p) != YY_LPAREN) {
            error_here(p, "type cannot be used as a value");
            return ty;
        }
        n = mk(p, YN_CAST, ty ? ty->line : cur(p)->line, ty ? ty->col : cur(p)->col);
        advance(p); /* ( */
        if (n) {
            n->a = ty;
            n->b = parse_expr(p);
            reject_value(p, n->b);
        } else {
            parse_expr(p);
        }
        expect(p, YY_RPAREN, "')'");
        return n;
    }
    if (k == YY_LPAREN) {
        yy_node *inner;
        advance(p);
        inner = parse_expr(p);
        expect(p, YY_RPAREN, "')'");
        return inner;
    }
    error_here(p, "expected an expression");
    return NULL;
}

static yy_node *parse_postfix(parser *p) {
    yy_node *n = parse_primary(p);
    if (!n) {
        return NULL;
    }
    for (;;) {
        soften(p);
        if (nl_breaks(p)) {
            break;
        }
        if (peek(p) == YY_LPAREN) {
            yy_node *c = mk(p, YN_CALL, n->line, n->col);
            yy_node *args = parse_args(p);
            if (c) {
                c->a = n;
                c->b = args;
                n = c;
            }
            continue;
        }
        if (peek(p) == YY_LBRACK) {
            yy_node *ix = mk_here(p, YN_INDEX);
            advance(p);
            if (ix) {
                ix->a = n;
                ix->b = parse_expr(p);
                reject_value(p, ix->b);
                n = ix;
            } else {
                parse_expr(p);
            }
            expect(p, YY_RBRACK, "']'");
            continue;
        }
        if (peek(p) == YY_DOT) {
            yy_node *m;
            advance(p);
            skip_nl(p);
            if (peek(p) == YY_DOLLAR || peek(p) == YY_DOLLAR_COUNT) {
                error_here(p, "system variables cannot be qualified");
                advance(p);
                continue;
            }
            if (peek(p) != YY_IDENT) {
                error_here(p, "expected a name after '.'");
                break;
            }
            m = mk_here(p, YN_MEMBER);
            if (m) {
                m->a = n;
                m->text = cur(p)->text;
                m->text_len = cur(p)->text_len;
                n = m;
            }
            advance(p);
            continue;
        }
        if (peek(p) == YY_LBRACE && is_name_path(n)) {
            yy_node *s = mk(p, YN_STRUCT_LIT, n->line, n->col);
            advance(p);
            p->lit_brace++;
            if (s) {
                s->a = n;
                s->b = parse_field_inits(p);
            } else {
                parse_field_inits(p);
            }
            p->lit_brace--;
            expect(p, YY_RBRACE, "'}'");
            n = s ? s : n;
            continue;
        }
        break;
    }
    return n;
}

static yy_node *parse_unary(parser *p) {
    int k;
    soften(p);
    if (nl_is_space(p)) {
        skip_nl(p);
    }
    k = peek(p);
    if (k == YY_PLUS || k == YY_MINUS || k == YY_BANG || k == YY_TILDE) {
        yy_node *n = mk_here(p, YN_UNARY);
        advance(p);
        skip_nl(p);
        if (n) {
            n->op = k;
            n->a = parse_unary(p);
        } else {
            parse_unary(p);
        }
        return n;
    }
    if (k == YY_STAR) {
        error_here(p, "unary '*' is not allowed");
        advance(p);
        skip_nl(p);
        parse_unary(p);
        return NULL;
    }
    if (k == YY_AMP) {
        error_here(p, "unary '&' is not allowed");
        advance(p);
        skip_nl(p);
        parse_unary(p);
        return NULL;
    }
    if (k == YY_ARROW || k == YY_PLUS_PLUS || k == YY_MINUS_MINUS) {
        advance(p);
        return NULL;
    }
    return parse_postfix(p);
}

static yy_node *parse_prec(parser *p, int min_prec) {
    yy_node *left = parse_unary(p);
    if (!left) {
        return NULL;
    }
    for (;;) {
        int k;
        int prec;
        soften(p);
        if (nl_breaks(p)) {
            break;
        }
        k = peek(p);
        if (k == YY_QUESTION && 1 >= min_prec) {
            yy_node *n = mk(p, YN_TERNARY, left->line, left->col);
            advance(p);
            skip_nl(p);
            if (n) {
                n->a = left;
                n->b = parse_prec(p, 0);
                if (!expect(p, YY_COLON, "':'")) {
                    return n;
                }
                n->c = parse_prec(p, 1);
                left = n;
            } else {
                parse_prec(p, 0);
                expect(p, YY_COLON, "':'");
                parse_prec(p, 1);
            }
            continue;
        }
        prec = bin_prec(k);
        if (prec < min_prec) {
            break;
        }
        {
            yy_node *n = mk(p, YN_BINARY, left->line, left->col);
            advance(p);
            skip_nl(p);
            if (n) {
                n->op = k;
                n->a = left;
                n->b = parse_prec(p, prec + 1);
                left = n;
            } else {
                parse_prec(p, prec + 1);
            }
        }
    }
    return left;
}

static yy_node *parse_expr(parser *p) {
    skip_nl(p);
    return parse_prec(p, 1);
}

static int end_stmt(parser *p) {
    int k;
    skip_diagnosed(p);
    k = peek(p);
    if (k == YY_SEMI || k == YY_NEWLINE) {
        advance(p);
        return 1;
    }
    if (k == YY_EOF || k == YY_RBRACE) {
        return 0;
    }
    error_here(p, "expected ';' or a newline to end the statement");
    return 0;
}

static size_t count_list(const yy_node *n) {
    size_t c = 0;
    for (; n; n = n->next) {
        c++;
    }
    return c;
}

static yy_node *parse_expr_list(parser *p) {
    yy_node *head = NULL;
    yy_node *tail = NULL;
    for (;;) {
        yy_node *e = parse_expr(p);
        int next;
        reject_value(p, e);
        add_list(&head, &tail, e);
        soften(p);
        if (nl_breaks(p) || peek(p) != YY_COMMA) {
            break;
        }
        advance(p);
        soften(p);
        if (nl_breaks(p)) {
            break;
        }
        next = peek(p);
        /* A trailing comma is allowed; don't invent an extra value. */
        if (next == YY_SEMI || next == YY_NEWLINE || next == YY_RBRACE ||
            next == YY_EOF || next == YY_RPAREN || next == YY_RBRACK ||
            next == YY_COLON) {
            break;
        }
    }
    return head;
}

static yy_node *parse_expr_or_assign(parser *p, int terminate) {
    yy_node *first = parse_expr(p);
    yy_node *lhs_h = NULL;
    yy_node *lhs_t = NULL;
    int op;
    soften(p);
    if (!nl_breaks(p) && (peek(p) == YY_COMMA || is_assign_op(peek(p)))) {
        yy_node *as = mk(p, YN_ASSIGN, first ? first->line : cur(p)->line,
                         first ? first->col : cur(p)->col);
        yy_node *rhs;
        size_t nL;
        size_t nR;
        add_list(&lhs_h, &lhs_t, first);
        while (peek(p) == YY_COMMA) {
            advance(p);
            add_list(&lhs_h, &lhs_t, parse_expr(p));
        }
        if (!is_assign_op(peek(p))) {
            error_here(p, "expected '='");
            op = YY_EQ;
        } else {
            op = peek(p);
            advance(p);
        }
        skip_nl(p);
        rhs = parse_expr_list(p);
        nL = count_list(lhs_h);
        nR = count_list(rhs);
        if (op != YY_EQ && nL != 1) {
            error_at(p, as ? as->line : 1, as ? as->col : 1,
                     "compound assignment has one left-hand side");
        }
        if (rhs && !(nR == 1 && rhs->kind == YN_CALL) && nL != nR) {
            error_at(p, as ? as->line : 1, as ? as->col : 1,
                     "assignment has %u left-hand values and %u right-hand values",
                     (unsigned)nL, (unsigned)nR);
        }
        for (first = lhs_h; first; first = first->next) {
            check_lhs(p, first);
        }
        if (as) {
            as->op = op;
            as->a = lhs_h;
            as->b = rhs;
        }
        if (terminate) {
            end_stmt(p);
        }
        return as;
    }
    reject_value(p, first);
    if (terminate) {
        end_stmt(p);
    }
    {
        yy_node *st = mk(p, YN_EXPR_STMT, first ? first->line : 1, first ? first->col : 1);
        if (st) {
            st->a = first;
        }
        return st;
    }
}

static yy_node *parse_var_decl(parser *p, int terminate) {
    yy_node *n = mk_here(p, YN_VAR);
    int is_const = 0;
    if (peek(p) == YY_CONST) {
        is_const = 1;
        advance(p);
        skip_nl(p);
    }
    if (n) {
        n->a = parse_type(p, TY_DECL);
        if (is_const) {
            n->flags = (uint16_t)(n->flags | YY_F_CONST);
        }
    } else {
        parse_type(p, TY_DECL);
    }
    if (!n || !n->a || !(n->a->flags & YY_F_EXPR_LIKE) || nl_is_space(p)) {
        skip_nl(p);
    }
    if (peek(p) == YY_PLACE) {
        error_here(p, "placeholder '_' cannot be declared as a variable");
        advance(p);
    } else if (peek(p) == YY_IDENT) {
        if (n) {
            n->text = cur(p)->text;
            n->text_len = cur(p)->text_len;
            n->line = cur(p)->line;
            n->col = cur(p)->col;
        }
        advance(p);
    } else {
        error_here(p, "expected a variable name");
    }
    soften(p);
    if (!nl_breaks(p) && peek(p) == YY_EQ) {
        advance(p);
        skip_nl(p);
        if (n) {
            n->b = parse_expr(p);
            reject_value(p, n->b);
        } else {
            yy_node *e = parse_expr(p);
            reject_value(p, e);
        }
    } else if (is_const) {
        error_at(p, n ? n->line : cur(p)->line, n ? n->col : cur(p)->col,
                 "const variable requires an initializer");
    }
    if (terminate) {
        end_stmt(p);
    }
    return n;
}

static int bindable_ident(const char *s, size_t n) {
    size_t i;
    if (n == 0 || s == NULL) {
        return 0;
    }
    if (s[0] == '_' && n == 1) {
        return 0;
    }
    if (!((s[0] >= 'A' && s[0] <= 'Z') || (s[0] >= 'a' && s[0] <= 'z') || s[0] == '_')) {
        return 0;
    }
    for (i = 1; i < n; i++) {
        unsigned char c = (unsigned char)s[i];
        if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
              (c >= '0' && c <= '9') || c == '_')) {
            return 0;
        }
    }
    /* Keywords and reserved words are not identifiers. Re-check via a tiny
       scan by asking the lexer classification indirectly: compare to the
       token name table by re-tokenizing is heavier. A local list is used. */
    {
        static const char *bad[] = {
            "as", "bool", "break", "case", "char", "class", "const", "continue",
            "default", "else", "f32", "f64", "false", "fn", "for", "i128", "i16",
            "i256", "i32", "i64", "i8", "if", "import", "in", "new", "nil",
            "return", "sizeof", "str", "struct", "switch", "this", "true",
            "u128", "u16", "u256", "u32", "u64", "u8", "using", "while",
            "Self", "and", "async", "await", "box", "enum", "extern", "from",
            "goto", "impl", "let", "match", "mut", "or", "pointer", "ptr",
            "pub", "ref", "self", "tie", "trait", "union", "var", "void",
            "where", "yield",
        };
        size_t b;
        for (b = 0; b < sizeof(bad) / sizeof(bad[0]); b++) {
            if (strlen(bad[b]) == n && memcmp(bad[b], s, n) == 0) {
                return 0;
            }
        }
    }
    return 1;
}

static yy_node *parse_import(parser *p) {
    yy_node *n = mk_here(p, YN_IMPORT);
    char path[512];
    size_t plen = 0;
    int quoted = 0;
    path[0] = '\0';
    advance(p); /* import */
    skip_nl(p);
    if (peek(p) == YY_STRING) {
        yy_token *t = cur(p);
        quoted = 1;
        if (n) {
            n->text = t->text;
            n->text_len = t->text_len;
            n->flags = (uint16_t)(n->flags | YY_F_QUOTED_PATH);
        }
        if (t->text && t->text_len < sizeof(path)) {
            memcpy(path, t->text, t->text_len);
            path[t->text_len] = '\0';
            plen = t->text_len;
        }
        advance(p);
    } else {
        if (peek(p) == YY_DOT) {
            advance(p);
            if (peek(p) == YY_DOT) {
                advance(p);
                if (n) {
                    n->flags = (uint16_t)(n->flags | YY_F_REL_DOTDOT);
                }
                memcpy(path, "..", 2);
                plen = 2;
            } else {
                if (n) {
                    n->flags = (uint16_t)(n->flags | YY_F_REL_DOT);
                }
                path[0] = '.';
                plen = 1;
            }
            path[plen] = '\0';
            if (!expect(p, YY_SLASH, "'/'")) {
                if (n) {
                    n->text = yy_arena_cstr(p->arena, path);
                    n->text_len = plen;
                }
                end_stmt(p);
                return n;
            }
            if (plen + 1 < sizeof(path)) {
                path[plen++] = '/';
                path[plen] = '\0';
            }
        }
        if (peek(p) != YY_IDENT) {
            error_here(p, "expected an import path");
        } else {
            for (;;) {
                yy_token *t;
                if (peek(p) != YY_IDENT) {
                    error_here(p, "expected a path segment");
                    break;
                }
                t = cur(p);
                if (plen && plen < sizeof(path) && path[plen - 1] != '/') {
                    if (plen + 1 < sizeof(path)) {
                        path[plen++] = '/';
                    }
                }
                if (t->text && plen + t->text_len < sizeof(path)) {
                    memcpy(path + plen, t->text, t->text_len);
                    plen += t->text_len;
                    path[plen] = '\0';
                }
                advance(p);
                soften(p);
                if (peek(p) == YY_SLASH) {
                    advance(p);
                    skip_nl(p);
                    continue;
                }
                break;
            }
        }
        if (n) {
            n->text = yy_arena_str(p->arena, path, plen);
            n->text_len = plen;
        }
    }
    soften(p);
    if (!nl_breaks(p) && peek(p) == YY_AS) {
        advance(p);
        skip_nl(p);
        if (peek(p) != YY_IDENT) {
            error_here(p, "expected a name after 'as'");
        } else {
            if (n) {
                n->a = make_ident_here(p);
            }
            advance(p);
        }
    } else {
        /* Last segment must be a bindable identifier when `as` is absent. */
        const char *seg = path;
        size_t seglen = plen;
        size_t i;
        for (i = 0; i < plen; i++) {
            if (path[i] == '/') {
                seg = path + i + 1;
            }
        }
        seglen = (size_t)(path + plen - seg);
        if (!bindable_ident(seg, seglen)) {
            error_at(p, n ? n->line : 1, n ? n->col : 1,
                     "import path requires 'as' because '%.*s' is not an identifier",
                     (int)seglen, seg);
        }
        (void)quoted;
    }
    end_stmt(p);
    return n;
}

static yy_node *parse_using(parser *p) {
    yy_node *n = mk_here(p, YN_USING);
    if (in_func(p)) {
        error_here(p, "cannot declare 'using' inside a function");
    }
    advance(p);
    skip_nl(p);
    if (peek(p) != YY_IDENT) {
        error_here(p, "expected a name after 'using'");
    } else {
        if (n) {
            n->text = cur(p)->text;
            n->text_len = cur(p)->text_len;
        }
        advance(p);
    }
    if (!expect(p, YY_EQ, "'='")) {
        end_stmt(p);
        return n;
    }
    if (n) {
        n->a = parse_type(p, TY_FULL);
    } else {
        parse_type(p, TY_FULL);
    }
    end_stmt(p);
    return n;
}

static yy_node *parse_params(parser *p) {
    yy_node *head = NULL;
    yy_node *tail = NULL;
    int seen_def = 0;
    const char *names[64];
    size_t name_lens[64];
    int nnames = 0;
    skip_nl(p);
    if (peek(p) == YY_RPAREN) {
        return NULL;
    }
    for (;;) {
        yy_node *param;
        int is_const = 0;
        yy_token *nt;
        skip_nl(p);
        if (peek(p) == YY_RPAREN) {
            break;
        }
        param = mk_here(p, YN_PARAM);
        if (peek(p) == YY_CONST) {
            is_const = 1;
            advance(p);
            skip_nl(p);
        }
        if (param) {
            param->a = parse_type(p, TY_DECL);
            if (is_const) {
                param->flags = (uint16_t)(param->flags | YY_F_CONST);
            }
        } else {
            parse_type(p, TY_DECL);
        }
        skip_nl(p);
        if (peek(p) == YY_PLACE) {
            if (param) {
                param->flags = (uint16_t)(param->flags | YY_F_PLACE);
            }
            advance(p);
        } else if (peek(p) == YY_IDENT) {
            nt = cur(p);
            if (param) {
                param->text = nt->text;
                param->text_len = nt->text_len;
            }
            if (nnames < 64 && nt->text) {
                int d;
                for (d = 0; d < nnames; d++) {
                    if (name_lens[d] == nt->text_len &&
                        memcmp(names[d], nt->text, nt->text_len) == 0) {
                        error_at(p, nt->line, nt->col, "duplicate parameter name '%.*s'",
                                 (int)nt->text_len, nt->text);
                        break;
                    }
                }
                names[nnames] = nt->text;
                name_lens[nnames] = nt->text_len;
                nnames++;
            }
            advance(p);
        } else {
            error_here(p, "expected a parameter name");
        }
        soften(p);
        if (peek(p) == YY_EQ) {
            int saved_body = p->in_body;
            /* Defaults are evaluated in the module, not as formals. */
            p->in_body = 0;
            advance(p);
            skip_nl(p);
            if (param) {
                param->b = parse_expr(p);
                reject_value(p, param->b);
            } else {
                yy_node *e = parse_expr(p);
                reject_value(p, e);
            }
            p->in_body = saved_body;
            seen_def = 1;
        } else if (seen_def) {
            error_here(p, "a parameter without a default cannot follow one with a default");
        }
        add_list(&head, &tail, param);
        soften(p);
        if (peek(p) == YY_COMMA) {
            advance(p);
            continue;
        }
        break;
    }
    return head;
}

static uint32_t count_params(const yy_node *n) {
    uint32_t c = 0;
    for (; n; n = n->next) {
        c++;
    }
    return c;
}

static yy_node *parse_block_body(parser *p, uint32_t params) {
    int saved_body = p->in_body;
    uint32_t saved_pc = p->param_count;
    int saved_loop = p->loop_depth;
    yy_node *body;
    push_scope(p, SC_FUNC);
    p->in_body = 1;
    p->param_count = params;
    p->loop_depth = 0;
    body = parse_block(p);
    p->loop_depth = saved_loop;
    p->param_count = saved_pc;
    p->in_body = saved_body;
    pop_scope(p);
    return body;
}

static yy_node *parse_function(parser *p) {
    yy_node *n = mk_here(p, YN_FN_DEF);
    uint32_t npc = 0;
    if (in_func(p)) {
        error_here(p, "cannot declare a function inside a function");
    }
    advance(p); /* fn */
    skip_nl(p);
    if (peek(p) != YY_IDENT) {
        error_here(p, "expected a function name");
    } else {
        if (n) {
            n->text = cur(p)->text;
            n->text_len = cur(p)->text_len;
        }
        advance(p);
    }
    if (!expect(p, YY_LPAREN, "'('")) {
        return n;
    }
    {
        int saved = p->in_body;
        p->in_body = 0;
        if (n) {
            n->a = parse_params(p);
            npc = count_params(n->a);
        } else {
            npc = count_params(parse_params(p));
        }
        p->in_body = saved;
    }
    expect(p, YY_RPAREN, "')'");
    if (n) {
        n->b = parse_fn_results(p, TY_FULL);
    } else {
        parse_fn_results(p, TY_FULL);
    }
    if (n) {
        n->c = parse_block_body(p, npc);
    } else {
        parse_block_body(p, npc);
    }
    return n;
}

static void check_dup_text(parser *p, yy_node *items, int kind, const char *what) {
    yy_node *i;
    for (i = items; i; i = i->next) {
        yy_node *j;
        if (i->kind != kind || !i->text) {
            continue;
        }
        for (j = i->next; j; j = j->next) {
            if (j->kind == kind && j->text && j->text_len == i->text_len &&
                memcmp(j->text, i->text, i->text_len) == 0) {
                error_at(p, j->line, j->col, "duplicate %s '%.*s'", what,
                         (int)j->text_len, j->text);
            }
        }
    }
}

static void check_method_params_vs_fields(parser *p, yy_node *items) {
    yy_node *f;
    for (f = items; f; f = f->next) {
        yy_node *fn;
        if (f->kind != YN_FIELD || !f->text) {
            continue;
        }
        for (fn = items; fn; fn = fn->next) {
            yy_node *param;
            if (fn->kind != YN_FN_DEF) {
                continue;
            }
            for (param = fn->a; param; param = param->next) {
                if (!param->text) {
                    continue;
                }
                if (param->text_len == f->text_len &&
                    memcmp(param->text, f->text, f->text_len) == 0) {
                    error_at(p, param->line, param->col,
                             "parameter '%.*s' has the same name as a field",
                             (int)param->text_len, param->text);
                }
            }
        }
    }
}

static yy_node *parse_field(parser *p) {
    yy_node *n = mk_here(p, YN_FIELD);
    if (n) {
        n->a = parse_type(p, TY_DECL);
    } else {
        parse_type(p, TY_DECL);
    }
    skip_nl(p);
    if (peek(p) != YY_IDENT) {
        error_here(p, "expected a field name");
    } else {
        if (n) {
            n->text = cur(p)->text;
            n->text_len = cur(p)->text_len;
        }
        advance(p);
    }
    soften(p);
    if (!nl_breaks(p) && peek(p) == YY_EQ) {
        advance(p);
        skip_nl(p);
        if (n) {
            n->b = parse_expr(p);
            reject_value(p, n->b);
        } else {
            reject_value(p, parse_expr(p));
        }
    }
    end_stmt(p);
    return n;
}

static yy_node *parse_dtor(parser *p, const char *class_name, size_t class_len) {
    yy_node *n = mk_here(p, YN_DTOR);
    advance(p); /* ~ */
    if (peek(p) != YY_IDENT) {
        error_here(p, "expected a destructor name");
    } else {
        yy_token *t = cur(p);
        if (n) {
            n->text = t->text;
            n->text_len = t->text_len;
        }
        if (!class_name || t->text_len != class_len ||
            memcmp(t->text, class_name, class_len) != 0) {
            error_at(p, t->line, t->col, "destructor name must match the class");
        }
        advance(p);
    }
    expect(p, YY_LPAREN, "'('");
    skip_nl(p);
    if (peek(p) != YY_RPAREN) {
        error_here(p, "a destructor has no parameters");
    }
    expect(p, YY_RPAREN, "')'");
    if (n) {
        n->a = parse_block_body(p, 0);
    } else {
        parse_block_body(p, 0);
    }
    return n;
}

static yy_node *parse_type_items(parser *p, int is_class, const char *owner, size_t owner_len) {
    yy_node *head = NULL;
    yy_node *tail = NULL;
    int dtors = 0;
    push_scope(p, is_class ? SC_CLASS : SC_STRUCT);
    for (;;) {
        int k;
        skip_nl(p);
        k = peek(p);
        if (k == YY_RBRACE || k == YY_EOF) {
            break;
        }
        if (k == YY_FN) {
            add_list(&head, &tail, parse_function(p));
            continue;
        }
        if (k == YY_STRUCT) {
            if (in_func(p)) {
                error_here(p, "cannot declare a struct inside a function");
            }
            add_list(&head, &tail, parse_struct(p));
            continue;
        }
        if (k == YY_CLASS) {
            if (in_func(p)) {
                error_here(p, "cannot declare a class inside a function");
            }
            add_list(&head, &tail, parse_class(p));
            continue;
        }
        if (k == YY_TILDE) {
            if (!is_class) {
                error_here(p, "only a class can have a destructor");
                advance(p);
                continue;
            }
            dtors++;
            if (dtors > 1) {
                error_here(p, "a class can have only one destructor");
            }
            add_list(&head, &tail, parse_dtor(p, owner, owner_len));
            continue;
        }
        if (k == YY_USING) {
            error_here(p, "'using' is not allowed inside a struct or class");
            add_list(&head, &tail, parse_using(p));
            continue;
        }
        if (type_start(k) || k == YY_CONST) {
            add_list(&head, &tail, parse_field(p));
            continue;
        }
        error_here(p, "expected a field, function, or nested type");
        if (k == YY_SEMI || k == YY_NEWLINE) {
            advance(p);
        } else {
            advance(p);
        }
        if (p->i + 1 >= p->ntoks) {
            break;
        }
    }
    pop_scope(p);
    check_dup_text(p, head, YN_FIELD, "field");
    if (is_class) {
        check_method_params_vs_fields(p, head);
    } else {
        check_method_params_vs_fields(p, head);
    }
    return head;
}

static yy_node *finish_agg(parser *p, yy_node *n, int is_class) {
    const char *name = n && n->text ? n->text : "";
    size_t nlen = n ? n->text_len : 0;
    if (!expect(p, YY_LBRACE, "'{'")) {
        end_stmt(p);
        return n;
    }
    if (n) {
        n->a = parse_type_items(p, is_class, name, nlen);
    } else {
        parse_type_items(p, is_class, name, nlen);
    }
    expect(p, YY_RBRACE, "'}'");
    end_stmt(p);
    return n;
}

static yy_node *parse_struct(parser *p) {
    yy_node *n = mk_here(p, YN_STRUCT_DEF);
    if (in_func(p)) {
        error_here(p, "cannot declare a struct inside a function");
    }
    advance(p);
    skip_nl(p);
    if (peek(p) != YY_IDENT) {
        error_here(p, "struct requires a name");
        if (peek(p) == YY_LBRACE) {
            return finish_agg(p, n, 0);
        }
        return n;
    }
    if (n) {
        n->text = cur(p)->text;
        n->text_len = cur(p)->text_len;
    }
    advance(p);
    return finish_agg(p, n, 0);
}

static yy_node *parse_class(parser *p) {
    yy_node *n = mk_here(p, YN_CLASS_DEF);
    if (in_func(p)) {
        error_here(p, "cannot declare a class inside a function");
    }
    advance(p);
    skip_nl(p);
    if (peek(p) != YY_IDENT) {
        error_here(p, "class requires a name");
        if (peek(p) == YY_LBRACE) {
            return finish_agg(p, n, 1);
        }
        return n;
    }
    if (n) {
        n->text = cur(p)->text;
        n->text_len = cur(p)->text_len;
    }
    advance(p);
    return finish_agg(p, n, 1);
}

static int looks_like_for_in(parser *p) {
    checkpoint c;
    int yes = 0;
    c = save_cp(p);
    skip_nl(p);
    if (peek(p) == YY_PLACE) {
        advance(p);
        skip_nl(p);
        yes = peek(p) == YY_IN;
        restore_cp(p, c);
        return yes;
    }
    if (peek(p) == YY_IDENT) {
        checkpoint c2 = save_cp(p);
        advance(p);
        skip_nl(p);
        if (peek(p) == YY_IN) {
            restore_cp(p, c);
            return 1;
        }
        restore_cp(p, c2);
    }
    if (type_start(peek(p))) {
        yy_node *t = parse_type(p, TY_DECL);
        if (t && p->nerrors == c.nerrors) {
            skip_nl(p);
            if (peek(p) == YY_IDENT) {
                advance(p);
                skip_nl(p);
                if (peek(p) == YY_IN) {
                    yes = 1;
                }
            }
        }
    }
    restore_cp(p, c);
    return yes;
}

static yy_node *parse_stmt_node(parser *p);

static yy_node *parse_for_real(parser *p) {
    yy_node *n;
    uint32_t line;
    uint32_t col;
    line = cur(p)->line;
    col = cur(p)->col;
    advance(p); /* for */
    if (!expect(p, YY_LPAREN, "'('")) {
        return NULL;
    }
    if (looks_like_for_in(p)) {
        n = mk(p, YN_FOR_IN, line, col);
        skip_nl(p);
        if (peek(p) == YY_PLACE) {
            if (n) {
                n->flags = (uint16_t)(n->flags | YY_F_PLACE);
            }
            advance(p);
        } else if (peek(p) == YY_IDENT) {
            checkpoint c = save_cp(p);
            yy_token *t = cur(p);
            advance(p);
            skip_nl(p);
            if (peek(p) == YY_IN) {
                if (n) {
                    n->text = t->text;
                    n->text_len = t->text_len;
                }
            } else {
                restore_cp(p, c);
                if (n) {
                    n->a = parse_type(p, TY_DECL);
                    n->flags = (uint16_t)(n->flags | YY_F_HAS_DECL);
                } else {
                    parse_type(p, TY_DECL);
                }
                skip_nl(p);
                if (peek(p) == YY_IDENT) {
                    if (n) {
                        n->text = cur(p)->text;
                        n->text_len = cur(p)->text_len;
                    }
                    advance(p);
                } else {
                    error_here(p, "expected a name");
                }
            }
        } else {
            if (n) {
                n->a = parse_type(p, TY_DECL);
                n->flags = (uint16_t)(n->flags | YY_F_HAS_DECL);
            } else {
                parse_type(p, TY_DECL);
            }
            skip_nl(p);
            if (peek(p) == YY_IDENT) {
                if (n) {
                    n->text = cur(p)->text;
                    n->text_len = cur(p)->text_len;
                }
                advance(p);
            } else {
                error_here(p, "expected a name");
            }
        }
        expect(p, YY_IN, "'in'");
        if (n) {
            n->b = parse_expr(p);
            reject_value(p, n->b);
        } else {
            reject_value(p, parse_expr(p));
        }
        expect(p, YY_RPAREN, "')'");
        skip_nl(p);
        p->loop_depth++;
        if (n) {
            n->c = parse_stmt_node(p);
        } else {
            parse_stmt_node(p);
        }
        p->loop_depth--;
        return n;
    }
    n = mk(p, YN_FOR, line, col);
    skip_nl(p);
    if (peek(p) != YY_SEMI) {
        if (looks_like_var_decl(p)) {
            if (n) {
                n->a = parse_var_decl(p, 0);
            } else {
                parse_var_decl(p, 0);
            }
        } else if (n) {
            n->a = parse_expr_or_assign(p, 0);
        } else {
            parse_expr_or_assign(p, 0);
        }
    }
    expect(p, YY_SEMI, "';'");
    skip_nl(p);
    if (peek(p) != YY_SEMI) {
        if (n) {
            n->b = parse_expr(p);
            reject_value(p, n->b);
        } else {
            reject_value(p, parse_expr(p));
        }
    }
    expect(p, YY_SEMI, "';'");
    skip_nl(p);
    if (peek(p) != YY_RPAREN) {
        if (n) {
            n->c = parse_expr_or_assign(p, 0);
        } else {
            parse_expr_or_assign(p, 0);
        }
    }
    expect(p, YY_RPAREN, "')'");
    skip_nl(p);
    p->loop_depth++;
    if (n) {
        n->d = parse_stmt_node(p);
    } else {
        parse_stmt_node(p);
    }
    p->loop_depth--;
    return n;
}

static yy_node *parse_stmt_list(parser *p, int stop_case) {
    yy_node *head = NULL;
    yy_node *tail = NULL;
    int guard = 0;
    while (guard++ < 100000) {
        size_t before;
        skip_nl(p);
        if (peek(p) == YY_RBRACE || peek(p) == YY_EOF) {
            break;
        }
        if (stop_case && (peek(p) == YY_CASE || peek(p) == YY_DEFAULT)) {
            break;
        }
        if (peek(p) == YY_SEMI) {
            yy_node *e = mk_here(p, YN_EMPTY);
            advance(p);
            add_list(&head, &tail, e);
            continue;
        }
        before = p->i;
        add_list(&head, &tail, parse_stmt_node(p));
        if (p->i == before) {
            error_here(p, "cannot parse statement");
            if (peek(p) != YY_EOF) {
                advance(p);
            } else {
                break;
            }
        }
    }
    return head;
}

static yy_node *parse_block(parser *p) {
    yy_node *n = mk_here(p, YN_BLOCK);
    if (!expect(p, YY_LBRACE, "'{'")) {
        return n;
    }
    if (n) {
        n->a = parse_stmt_list(p, 0);
    } else {
        parse_stmt_list(p, 0);
    }
    skip_nl(p);
    if (peek(p) == YY_RBRACE) {
        advance(p);
    } else {
        error_here(p, "expected '}'");
    }
    return n;
}

static yy_node *parse_if(parser *p) {
    yy_node *n = mk_here(p, YN_IF);
    advance(p);
    if (!expect(p, YY_LPAREN, "'('")) {
        return n;
    }
    if (n) {
        n->a = parse_expr(p);
        reject_value(p, n->a);
    } else {
        reject_value(p, parse_expr(p));
    }
    expect(p, YY_RPAREN, "')'");
    skip_nl(p);
    if (n) {
        n->b = parse_stmt_node(p);
    } else {
        parse_stmt_node(p);
    }
    if (peek(p) == YY_ELSE) {
        advance(p);
        skip_nl(p);
        if (n) {
            n->c = parse_stmt_node(p);
        } else {
            parse_stmt_node(p);
        }
    }
    return n;
}

static yy_node *parse_while(parser *p) {
    yy_node *n = mk_here(p, YN_WHILE);
    advance(p);
    expect(p, YY_LPAREN, "'('");
    if (n) {
        n->a = parse_expr(p);
        reject_value(p, n->a);
    } else {
        reject_value(p, parse_expr(p));
    }
    expect(p, YY_RPAREN, "')'");
    skip_nl(p);
    p->loop_depth++;
    if (n) {
        n->b = parse_stmt_node(p);
    } else {
        parse_stmt_node(p);
    }
    p->loop_depth--;
    return n;
}

static yy_node *parse_switch(parser *p) {
    yy_node *n = mk_here(p, YN_SWITCH);
    yy_node *head = NULL;
    yy_node *tail = NULL;
    int defaults = 0;
    advance(p);
    expect(p, YY_LPAREN, "'('");
    if (n) {
        n->a = parse_expr(p);
        reject_value(p, n->a);
    } else {
        reject_value(p, parse_expr(p));
    }
    expect(p, YY_RPAREN, "')'");
    skip_nl(p);
    if (!expect(p, YY_LBRACE, "'{'")) {
        return n;
    }
    for (;;) {
        yy_node *arm;
        skip_nl(p);
        if (peek(p) == YY_RBRACE || peek(p) == YY_EOF) {
            break;
        }
        if (peek(p) == YY_CASE) {
            arm = mk_here(p, YN_CASE);
            advance(p);
            if (arm) {
                arm->a = parse_expr_list(p);
            } else {
                parse_expr_list(p);
            }
            expect(p, YY_COLON, "':'");
            if (arm) {
                yy_node *blk = mk_here(p, YN_BLOCK);
                if (blk) {
                    blk->a = parse_stmt_list(p, 1);
                }
                arm->b = blk;
            } else {
                parse_stmt_list(p, 1);
            }
            add_list(&head, &tail, arm);
            continue;
        }
        if (peek(p) == YY_DEFAULT) {
            arm = mk_here(p, YN_CASE);
            defaults++;
            advance(p);
            if (arm) {
                arm->flags = (uint16_t)(arm->flags | YY_F_DEFAULT_ARM);
            }
            expect(p, YY_COLON, "':'");
            if (arm) {
                yy_node *blk = mk_here(p, YN_BLOCK);
                if (blk) {
                    blk->a = parse_stmt_list(p, 1);
                }
                arm->b = blk;
            } else {
                parse_stmt_list(p, 1);
            }
            add_list(&head, &tail, arm);
            continue;
        }
        error_here(p, "expected 'case' or 'default'");
        advance(p);
        if (peek(p) == YY_EOF) {
            break;
        }
    }
    if (peek(p) == YY_RBRACE) {
        advance(p);
    } else {
        error_here(p, "expected '}'");
    }
    if (defaults != 1) {
        error_at(p, n ? n->line : 1, n ? n->col : 1,
                 "switch must have exactly one default");
    }
    if (n) {
        n->b = head;
    }
    return n;
}

static yy_node *parse_return(parser *p) {
    yy_node *n = mk_here(p, YN_RETURN);
    advance(p);
    if (peek(p) == YY_NEWLINE || peek(p) == YY_SEMI || peek(p) == YY_RBRACE ||
        peek(p) == YY_EOF) {
        end_stmt(p);
        return n;
    }
    if (n) {
        n->a = parse_expr_list(p);
    } else {
        parse_expr_list(p);
    }
    end_stmt(p);
    return n;
}

static yy_node *parse_stmt_node(parser *p) {
    int k;
    skip_nl(p);
    k = peek(p);
    if (k == YY_IF) {
        return parse_if(p);
    }
    if (k == YY_WHILE) {
        return parse_while(p);
    }
    if (k == YY_FOR) {
        return parse_for_real(p);
    }
    if (k == YY_SWITCH) {
        return parse_switch(p);
    }
    if (k == YY_BREAK || k == YY_CONTINUE) {
        yy_node *n = mk_here(p, k == YY_BREAK ? YN_BREAK : YN_CONTINUE);
        if (p->loop_depth <= 0) {
            error_here(p, "'%s' is outside a loop", k == YY_BREAK ? "break" : "continue");
        }
        advance(p);
        end_stmt(p);
        return n;
    }
    if (k == YY_RETURN) {
        return parse_return(p);
    }
    if (k == YY_LBRACE) {
        return parse_block(p);
    }
    if (k == YY_IMPORT) {
        return parse_import(p);
    }
    if (k == YY_USING) {
        return parse_using(p);
    }
    if (k == YY_STRUCT) {
        return parse_struct(p);
    }
    if (k == YY_CLASS) {
        return parse_class(p);
    }
    if (k == YY_FN && p->i + 1 < p->ntoks) {
        size_t j = p->i + 1;
        while (j < p->ntoks && p->toks[j].kind == YY_NEWLINE) {
            j++;
        }
        if (j < p->ntoks && p->toks[j].kind == YY_IDENT) {
            return parse_function(p);
        }
    }
    if (k == YY_CONST || looks_like_var_decl(p)) {
        return parse_var_decl(p, 1);
    }
    if (k == YY_CASE || k == YY_DEFAULT || k == YY_ELSE) {
        error_here(p, "unexpected '%s'", yy_tok_name(k));
        advance(p);
        return NULL;
    }
    return parse_expr_or_assign(p, 1);
}

static void take_lexer_errors(parser *p, yy_error *errs, int count) {
    yy_error *e;
    for (e = errs; e; e = e->next) {
        *p->err_tail = e;
        p->err_tail = &e->next;
        p->last_err = e;
    }
    p->nerrors += count;
}

yy_result *yy_parse(const char *filename, const char *src, size_t len) {
    yy_arena *arena = yy_arena_new();
    yy_lex_out lx;
    parser p;
    yy_result *r;
    yy_node *mod;
    if (!arena) {
        return NULL;
    }
    memset(&lx, 0, sizeof(lx));
    yy_tokenize(arena, filename, src, len, &lx);
    memset(&p, 0, sizeof(p));
    p.filename = filename ? filename : "<input>";
    p.arena = arena;
    p.toks = lx.toks;
    p.ntoks = lx.count ? lx.count : 1;
    p.err_tail = &p.err_head;
    if (lx.count == 0) {
        /* Guarantee an EOF token so the parser can finish. */
        p.toks = (yy_token *)yy_arena_alloc(arena, sizeof(yy_token), 8);
        if (p.toks) {
            memset(p.toks, 0, sizeof(yy_token));
            p.toks[0].kind = YY_EOF;
            p.toks[0].line = 1;
            p.toks[0].col = 1;
            p.ntoks = 1;
        }
    }
    take_lexer_errors(&p, lx.errors, lx.error_count);
    mod = mk(&p, YN_MODULE, 1, 1);
    if (mod && p.toks) {
        mod->a = parse_stmt_list(&p, 0);
        skip_nl(&p);
        if (peek(&p) == YY_RBRACE) {
            error_here(&p, "unexpected '}'");
        } else if (peek(&p) != YY_EOF) {
            error_here(&p, "unexpected token after the module");
        }
    }
    r = (yy_result *)calloc(1, sizeof(*r));
    if (!r) {
        free(lx.toks);
        yy_arena_free(arena);
        return NULL;
    }
    r->root = mod;
    r->errors = p.err_head;
    r->error_count = p.nerrors;
    r->filename = yy_arena_cstr(arena, p.filename);
    r->arena = arena;
    free(lx.toks);
    return r;
}

void yy_result_free(yy_result *r) {
    if (!r) {
        return;
    }
    yy_arena_free((yy_arena *)r->arena);
    free(r);
}
