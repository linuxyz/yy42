#include "parse.h"
#include "lex.h"

#include <stdarg.h>
#include <string.h>

enum { LV_MOD = 0, LV_FN = 1, LV_TYPE = 2 };

typedef struct P {
    Module *m;
    Token *ts;
    int n;
    int i;
    int nest;
    int level;
    bool in_class;
} P;

typedef struct Save {
    int i;
    int nest;
    int spec_errors;
    bool spec;
} Save;

static Token *cur(P *p) {
    while (p->nest > 0 && p->i < p->n && p->ts[p->i].kind == TK_NL) {
        p->i++;
    }
    if (p->i >= p->n) {
        return &p->ts[p->n - 1];
    }
    return &p->ts[p->i];
}

static Token *adv(P *p) {
    Token *t = cur(p);
    if (t->kind != TK_EOF && p->i < p->n) {
        p->i++;
    }
    return t;
}

static void error(P *p, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    SrcPos pos = cur(p)->pos;
    if (p->m->diag.spec) {
        p->m->diag.spec_errors++;
        va_end(ap);
        return;
    }
    fprintf(stderr, "%s:%d:%d: error: ", pos.file ? pos.file : "?", pos.line, pos.col);
    vfprintf(stderr, fmt, ap);
    fputc('\n', stderr);
    p->m->diag.nerror++;
    va_end(ap);
}

static void *A_(P *p, size_t n) {
    return arena_alloc(&p->m->arena, n, 8);
}

static int seq(P *p) {
    return ++p->m->seq_counter;
}

static Save psave(P *p) {
    Save s;
    s.i = p->i;
    s.nest = p->nest;
    s.spec_errors = p->m->diag.spec_errors;
    s.spec = p->m->diag.spec;
    return s;
}

static void prestore(P *p, Save s) {
    p->i = s.i;
    p->nest = s.nest;
    p->m->diag.spec_errors = s.spec_errors;
    p->m->diag.spec = s.spec;
}

static void skip_nls(P *p) {
    while (cur(p)->kind == TK_NL) {
        adv(p);
    }
}

static int is_name_tok(TkKind k) {
    /* `in` is a keyword, and also the name of sys/io.in. */
    return k == TK_IDENT || k == TK_KW_IN;
}

static int is_builtin_tok(TkKind k) {
    return k >= TK_KW_BOOL && k <= TK_KW_F64;
}

static TypeKind builtin_kind(TkKind k) {
    switch (k) {
    case TK_KW_BOOL: return TY_BOOL;
    case TK_KW_CHAR: return TY_CHAR;
    case TK_KW_STR: return TY_STR;
    case TK_KW_I8: return TY_I8;
    case TK_KW_I16: return TY_I16;
    case TK_KW_I32: return TY_I32;
    case TK_KW_I64: return TY_I64;
    case TK_KW_I128: return TY_I128;
    case TK_KW_I256: return TY_I256;
    case TK_KW_U8: return TY_U8;
    case TK_KW_U16: return TY_U16;
    case TK_KW_U32: return TY_U32;
    case TK_KW_U64: return TY_U64;
    case TK_KW_U128: return TY_U128;
    case TK_KW_U256: return TY_U256;
    case TK_KW_F32: return TY_F32;
    case TK_KW_F64: return TY_F64;
    default: return TY_NONE;
    }
}

static int starts_type(TkKind k) {
    return is_builtin_tok(k) || k == TK_KW_FN || k == TK_IDENT || k == TK_LPAREN;
}

static int starts_expr(TkKind k) {
    if (starts_type(k)) {
        return 1;
    }
    switch (k) {
    case TK_INT:
    case TK_FLOAT:
    case TK_STR:
    case TK_CHAR:
    case TK_DOLLAR:
    case TK_KW_TRUE:
    case TK_KW_FALSE:
    case TK_KW_NIL:
    case TK_KW_NEW:
    case TK_KW_SIZEOF:
    case TK_KW_THIS:
    case TK_LPAREN:
    case TK_LBRACK:
    case TK_PLUS:
    case TK_MINUS:
    case TK_BANG:
    case TK_TILDE:
    case TK_STAR:
        return 1;
    default:
        return 0;
    }
}

static Expr *ex_new(P *p, ExprKind k, SrcPos pos) {
    Expr *e = A_(p, sizeof *e);
    e->kind = k;
    e->pos = pos;
    e->seq = seq(p);
    e->local_slot = -1;
    e->field_index = -1;
    return e;
}

static Stmt *st_new(P *p, StmtKind k, SrcPos pos) {
    Stmt *s = A_(p, sizeof *s);
    s->kind = k;
    s->pos = pos;
    s->seq = seq(p);
    s->local_slot = -1;
    s->for_slot = -1;
    return s;
}

static void need(P *p, TkKind k, const char *what) {
    if (cur(p)->kind == k) {
        adv(p);
        return;
    }
    error(p, "expected %s", what);
}

static void open_paren(P *p) {
    need(p, TK_LPAREN, "'('");
    p->nest++;
}

static void close_paren(P *p) {
    if (cur(p)->kind == TK_RPAREN) {
        adv(p);
    } else {
        error(p, "expected ')'");
    }
    if (p->nest > 0) {
        p->nest--;
    }
}

static void open_brack(P *p) {
    need(p, TK_LBRACK, "'['");
    p->nest++;
}

static void close_brack(P *p) {
    if (cur(p)->kind == TK_RBRACK) {
        adv(p);
    } else {
        error(p, "expected ']'");
    }
    if (p->nest > 0) {
        p->nest--;
    }
}

static void open_lit(P *p) {
    need(p, TK_LBRACE, "'{'");
    p->nest++;
}

static void close_lit(P *p) {
    if (cur(p)->kind == TK_RBRACE) {
        adv(p);
    } else {
        error(p, "expected '}'");
    }
    if (p->nest > 0) {
        p->nest--;
    }
}

static void expect_end(P *p) {
    TkKind k = cur(p)->kind;
    if (k == TK_SEMI || k == TK_NL) {
        adv(p);
        return;
    }
    if (k == TK_RBRACE || k == TK_EOF) {
        return;
    }
    error(p, "expected end of statement");
    if (k != TK_EOF) {
        adv(p);
    }
}

static Expr *parse_expr(P *p);
static AstType *parse_type(P *p);
static Stmt *parse_stmt(P *p);
static Stmt *parse_block(P *p);

static int prec_of(TkKind k) {
    switch (k) {
    case TK_STAR:
    case TK_SLASH:
    case TK_PERCENT:
        return 100;
    case TK_PLUS:
    case TK_MINUS:
        return 90;
    case TK_SHL:
    case TK_SHR:
        return 80;
    case TK_LT:
    case TK_GT:
    case TK_LE:
    case TK_GE:
        return 70;
    case TK_EQEQ:
    case TK_NE:
        return 60;
    case TK_AMP:
        return 50;
    case TK_CARET:
        return 40;
    case TK_PIPE:
        return 30;
    case TK_AND:
        return 20;
    case TK_OR:
        return 10;
    case TK_QMARK:
        return 5;
    default:
        return -1;
    }
}

static int stop_expr(P *p) {
    TkKind k = cur(p)->kind;
    if (p->nest == 0 && (k == TK_NL || k == TK_SEMI || k == TK_RBRACE || k == TK_EOF)) {
        return 1;
    }
    if (k == TK_COMMA || k == TK_RPAREN || k == TK_RBRACK || k == TK_RBRACE || k == TK_COLON ||
        k == TK_SEMI || k == TK_EOF) {
        return 1;
    }
    if (k == TK_EQ || k == TK_PLUS_EQ || k == TK_MINUS_EQ || k == TK_STAR_EQ || k == TK_SLASH_EQ ||
        k == TK_PERCENT_EQ || k == TK_SHL_EQ || k == TK_SHR_EQ || k == TK_AMP_EQ || k == TK_PIPE_EQ ||
        k == TK_CARET_EQ) {
        return 1;
    }
    return 0;
}

static void parse_qual(P *p, const char ***out, int *n) {
    const char **q = NULL;
    int nq = 0;
    if (cur(p)->kind != TK_IDENT) {
        error(p, "expected name");
        *out = NULL;
        *n = 0;
        return;
    }
    for (;;) {
        Token *t = adv(p);
        q = yrealloc(q, (size_t)(nq + 1) * sizeof *q);
        q[nq++] = t->text ? t->text : "";
        if (cur(p)->kind != TK_DOT) {
            break;
        }
        /* Qualified type or value. Don't cross a newline at statement level:
           the caller is inside an expression or type where DOT was already seen
           only when nest handling applies. Here DOT is explicit. */
        if (p->nest == 0) {
            /* peek raw next without skipping — cur() doesn't skip NL at nest 0.
               If DOT is current we consume it. A newline before DOT means the
               name already ended; caller shouldn't call us then. */
        }
        adv(p);
        if (!is_name_tok(cur(p)->kind)) {
            error(p, "expected name after '.'");
            break;
        }
    }
    *out = q;
    *n = nq;
}

static AstType *at_new(P *p, int kind, SrcPos pos) {
    AstType *t = A_(p, sizeof *t);
    t->kind = kind;
    t->pos = pos;
    return t;
}

static int apply_array_suffix(P *p, AstType **base) {
    if (cur(p)->kind != TK_LBRACK) {
        return 0;
    }
    SrcPos pos = cur(p)->pos;
    open_brack(p);
    AstType *suf = at_new(p, 3, pos);
    suf->elem = *base;
    if (cur(p)->kind == TK_RBRACK) {
        close_brack(p);
        suf->ndim = 0;
        *base = suf;
        return 1;
    }
    if (cur(p)->kind == TK_COMMA) {
        int commas = 0;
        while (cur(p)->kind == TK_COMMA) {
            adv(p);
            commas++;
            if (cur(p)->kind != TK_COMMA && cur(p)->kind != TK_RBRACK) {
                error(p, "unsized rectangular type cannot mix in a length");
                break;
            }
        }
        close_brack(p);
        suf->unsized_rect = true;
        suf->unsized_rank = commas + 1;
        suf->rect = true;
        *base = suf;
        return 1;
    }
    Expr **dims = NULL;
    int nd = 0;
    while (cur(p)->kind != TK_RBRACK && cur(p)->kind != TK_EOF) {
        Expr *e = parse_expr(p);
        dims = yrealloc(dims, (size_t)(nd + 1) * sizeof *dims);
        dims[nd++] = e;
        if (cur(p)->kind == TK_COMMA) {
            adv(p);
            if (cur(p)->kind == TK_RBRACK) {
                error(p, "array type cannot end with an empty dimension");
                break;
            }
            continue;
        }
        break;
    }
    close_brack(p);
    suf->dim_exprs = dims;
    suf->ndim = nd;
    suf->rect = nd > 1;
    *base = suf;
    return 1;
}

static AstType *parse_type_primary(P *p);

/* Suffixes wrap left to right, which makes the leftmost suffix innermost.
   The language wants the leftmost dimension on the outside, so reverse a
   run of array suffixes just added around a non-array primary. */
static AstType *reverse_suffixes(AstType *t) {
    AstType *nodes[16];
    int nn = 0;
    AstType *cur = t;
    while (cur && cur->kind == 3 && nn < 16) {
        nodes[nn++] = cur;
        cur = cur->elem;
    }
    if (nn < 2) {
        return t;
    }
    AstType *prim = cur;
    for (int i = 0; i < nn; i++) {
        nodes[i]->elem = (i == 0) ? prim : nodes[i - 1];
    }
    return nodes[nn - 1];
}

static AstType *parse_type(P *p) {
    AstType *t = parse_type_primary(p);
    if (!t) {
        return NULL;
    }
    int any = 0;
    while (cur(p)->kind == TK_LBRACK) {
        apply_array_suffix(p, &t);
        any = 1;
    }
    if (any) {
        t = reverse_suffixes(t);
    }
    return t;
}

static AstType *parse_fn_type(P *p) {
    SrcPos pos = cur(p)->pos;
    need(p, TK_KW_FN, "'fn'");
    AstType *t = at_new(p, 4, pos);
    open_paren(p);
    if (cur(p)->kind != TK_RPAREN) {
        for (;;) {
            AstType *pt = parse_type(p);
            t->fn_params = yrealloc(t->fn_params, (size_t)(t->nfn_params + 1) * sizeof *t->fn_params);
            t->fn_params[t->nfn_params++] = pt;
            if (cur(p)->kind == TK_COMMA) {
                adv(p);
                if (cur(p)->kind == TK_RPAREN) {
                    break;
                }
                continue;
            }
            break;
        }
    }
    close_paren(p);
    if (cur(p)->kind == TK_LPAREN) {
        open_paren(p);
        while (cur(p)->kind != TK_RPAREN && cur(p)->kind != TK_EOF) {
            AstType *rt = parse_type(p);
            t->fn_results = yrealloc(t->fn_results, (size_t)(t->nfn_results + 1) * sizeof *t->fn_results);
            t->fn_results[t->nfn_results++] = rt;
            if (cur(p)->kind == TK_COMMA) {
                adv(p);
                if (cur(p)->kind == TK_RPAREN) {
                    break;
                }
                continue;
            }
            break;
        }
        close_paren(p);
        if (t->nfn_results < 2) {
            error(p, "one result is not written in parentheses");
        }
    } else if (starts_type(cur(p)->kind) && cur(p)->kind != TK_LBRACE) {
        /* A following '{' is a body, not a type. A following ident might be
           the variable name of a declaration (`fn(i32) action`) rather than a
           result type. Callers that need a result disambiguate. Here, if the
           next token can start a type AND this is unambiguously a result
           (builtin, fn, or ident followed by a type-continuation), take it.
           Ident-only is ambiguous with a declarator name. */
        TkKind k = cur(p)->kind;
        int take = 0;
        if (is_builtin_tok(k) || k == TK_KW_FN || k == TK_LPAREN) {
            take = 1;
        } else if (k == TK_IDENT) {
            Save s = psave(p);
            p->m->diag.spec = true;
            int before = p->m->diag.spec_errors;
            const char **q = NULL;
            int nq = 0;
            parse_qual(p, &q, &nq);
            TkKind nx = cur(p)->kind;
            int ok = p->m->diag.spec_errors == before &&
                     (nx == TK_LBRACK || nx == TK_DOT || nx == TK_LPAREN);
            prestore(p, s);
            /* If the name is followed by '[' '.' or '(' it continues a type.
               A bare name here is the declarator, not a result type.
               Inside a parenthesized result list this function isn't used. */
            take = ok;
            (void)q;
        }
        if (take) {
            AstType *rt = parse_type(p);
            t->fn_results = yrealloc(t->fn_results, sizeof *t->fn_results);
            t->fn_results[t->nfn_results++] = rt;
        }
    }
    return t;
}

static AstType *parse_type_primary(P *p) {
    Token *t = cur(p);
    if (is_builtin_tok(t->kind)) {
        AstType *a = at_new(p, 2, t->pos);
        a->builtin = builtin_kind(t->kind);
        adv(p);
        return a;
    }
    if (t->kind == TK_KW_FN) {
        return parse_fn_type(p);
    }
    if (t->kind == TK_IDENT) {
        AstType *a = at_new(p, 1, t->pos);
        parse_qual(p, &a->qname, &a->nqname);
        return a;
    }
    if (t->kind == TK_LPAREN) {
        SrcPos pos = t->pos;
        open_paren(p);
        AstType *inner = parse_type(p);
        close_paren(p);
        AstType *a = at_new(p, 5, pos);
        a->elem = inner;
        return a;
    }
    error(p, "expected a type");
    return at_new(p, 2, t->pos);
}

static Expr *parse_unary(P *p);
static Expr *parse_prec(P *p, int min_prec);

static Expr *parse_expr(P *p) {
    return parse_prec(p, 0);
}

static void add_arg(Expr *call, Expr *a, bool star) {
    call->args = yrealloc(call->args, (size_t)(call->nargs + 1) * sizeof *call->args);
    call->stars = yrealloc(call->stars, (size_t)(call->nargs + 1) * sizeof *call->stars);
    call->args[call->nargs] = a;
    call->stars[call->nargs] = star;
    call->nargs++;
}

static Expr *parse_call_after(P *p, Expr *callee) {
    SrcPos pos = cur(p)->pos;
    open_paren(p);
    Expr *e = ex_new(p, EX_CALL, pos);
    e->a = callee;
    if (cur(p)->kind != TK_RPAREN) {
        for (;;) {
            bool star = false;
            if (cur(p)->kind == TK_STAR) {
                star = true;
                adv(p);
            }
            Expr *arg = parse_expr(p);
            add_arg(e, arg, star);
            if (cur(p)->kind == TK_COMMA) {
                adv(p);
                if (cur(p)->kind == TK_RPAREN) {
                    break;
                }
                continue;
            }
            break;
        }
    }
    close_paren(p);
    return e;
}

static Expr *parse_index_after(P *p, Expr *base) {
    SrcPos pos = cur(p)->pos;
    open_brack(p);
    Expr *e = ex_new(p, EX_INDEX, pos);
    e->a = base;
    if (cur(p)->kind == TK_RBRACK) {
        e->dim_query = true;
        e->dim_commas = 0;
        close_brack(p);
        return e;
    }
    if (cur(p)->kind == TK_COMMA) {
        int commas = 0;
        while (cur(p)->kind == TK_COMMA) {
            adv(p);
            commas++;
        }
        e->dim_query = true;
        e->dim_commas = commas;
        close_brack(p);
        return e;
    }
    while (cur(p)->kind != TK_RBRACK && cur(p)->kind != TK_EOF) {
        Expr *ix = parse_expr(p);
        e->list = yrealloc(e->list, (size_t)(e->nlist + 1) * sizeof *e->list);
        e->list[e->nlist++] = ix;
        if (cur(p)->kind == TK_COMMA) {
            adv(p);
            if (cur(p)->kind == TK_RBRACK) {
                break;
            }
            continue;
        }
        break;
    }
    close_brack(p);
    return e;
}

static void parse_inits(P *p, Expr *e) {
    if (cur(p)->kind == TK_RPAREN || cur(p)->kind == TK_RBRACE) {
        return;
    }
    for (;;) {
        if (cur(p)->kind != TK_IDENT) {
            error(p, "expected field name");
            break;
        }
        const char *nm = adv(p)->text;
        need(p, TK_COLON, "':'");
        Expr *v = parse_expr(p);
        e->init_names = yrealloc(e->init_names, (size_t)(e->ninits + 1) * sizeof *e->init_names);
        e->init_exprs = yrealloc(e->init_exprs, (size_t)(e->ninits + 1) * sizeof *e->init_exprs);
        e->init_names[e->ninits] = nm;
        e->init_exprs[e->ninits] = v;
        e->ninits++;
        if (cur(p)->kind == TK_COMMA) {
            adv(p);
            if (cur(p)->kind == TK_RPAREN || cur(p)->kind == TK_RBRACE) {
                break;
            }
            continue;
        }
        break;
    }
}

static Expr *parse_postfix(P *p, Expr *e) {
    for (;;) {
        if (p->nest == 0 && cur(p)->kind == TK_NL) {
            break;
        }
        if (cur(p)->kind == TK_LPAREN) {
            e = parse_call_after(p, e);
            continue;
        }
        if (cur(p)->kind == TK_LBRACK) {
            e = parse_index_after(p, e);
            continue;
        }
        if (cur(p)->kind == TK_DOT) {
            SrcPos pos = cur(p)->pos;
            adv(p);
            if (!is_name_tok(cur(p)->kind)) {
                error(p, "expected name after '.'");
                break;
            }
            Token *id = adv(p);
            Expr *f = ex_new(p, EX_FIELD, pos);
            f->a = e;
            f->text = id->text;
            e = f;
            continue;
        }
        break;
    }
    return e;
}

static Expr *parse_primary(P *p) {
    Token *t = cur(p);
    SrcPos pos = t->pos;
    if (t->kind == TK_INT) {
        adv(p);
        Expr *e = ex_new(p, EX_INT, pos);
        e->text = t->text;
        e->text_len = t->len;
        e->int_base = t->base ? t->base : 10;
        return e;
    }
    if (t->kind == TK_FLOAT) {
        adv(p);
        Expr *e = ex_new(p, EX_FLOAT, pos);
        e->text = t->text;
        e->text_len = t->len;
        e->lit_f32 = t->f32;
        e->lit_f64 = t->f64;
        return e;
    }
    if (t->kind == TK_STR) {
        adv(p);
        Expr *e = ex_new(p, EX_STR, pos);
        e->text = t->text;
        e->text_len = t->len;
        return e;
    }
    if (t->kind == TK_CHAR) {
        adv(p);
        Expr *e = ex_new(p, EX_CHAR, pos);
        e->char_val = t->ch;
        return e;
    }
    if (t->kind == TK_KW_TRUE || t->kind == TK_KW_FALSE) {
        adv(p);
        Expr *e = ex_new(p, EX_BOOL, pos);
        e->bool_val = t->kind == TK_KW_TRUE;
        return e;
    }
    if (t->kind == TK_KW_NIL) {
        adv(p);
        return ex_new(p, EX_NIL, pos);
    }
    if (t->kind == TK_DOLLAR) {
        adv(p);
        Expr *e = ex_new(p, EX_DOLLAR, pos);
        e->dollar_count = t->dollar_count;
        e->dollar_big = t->dollar_big;
        e->dollar_u = t->dollar_u;
        return e;
    }
    if (t->kind == TK_KW_THIS) {
        adv(p);
        return ex_new(p, EX_THIS, pos);
    }
    if (t->kind == TK_KW_NEW) {
        adv(p);
        Expr *e = ex_new(p, EX_NEW, pos);
        if (cur(p)->kind == TK_IDENT) {
            parse_qual(p, &e->qname, &e->nqname);
        }
        open_paren(p);
        parse_inits(p, e);
        close_paren(p);
        return e;
    }
    if (t->kind == TK_KW_SIZEOF) {
        adv(p);
        Expr *e = ex_new(p, EX_SIZEOF, pos);
        open_paren(p);
        e->atype = parse_type(p);
        close_paren(p);
        return e;
    }
    if (is_builtin_tok(t->kind) || t->kind == TK_KW_FN) {
        AstType *ty = parse_type(p);
        if (cur(p)->kind == TK_LPAREN) {
            open_paren(p);
            Expr *e = ex_new(p, EX_CAST, pos);
            e->atype = ty;
            e->a = parse_expr(p);
            close_paren(p);
            return parse_postfix(p, e);
        }
        error(p, "expected '(' after type");
        Expr *e = ex_new(p, EX_CAST, pos);
        e->atype = ty;
        return e;
    }
    if (t->kind == TK_IDENT) {
        const char **q = NULL;
        int nq = 0;
        parse_qual(p, &q, &nq);
        if (cur(p)->kind == TK_LBRACE) {
            Expr *e = ex_new(p, EX_STRUCT, pos);
            e->qname = q;
            e->nqname = nq;
            open_lit(p);
            if (cur(p)->kind != TK_RBRACE) {
                parse_inits(p, e);
            }
            close_lit(p);
            return parse_postfix(p, e);
        }
        Expr *e = ex_new(p, EX_NAME, pos);
        e->qname = q;
        e->nqname = nq;
        e->text = nq ? q[0] : "";
        if (nq == 1) {
            e->text = q[0];
        } else if (nq > 1) {
            /* a.b parsed as a name path; represent as field chain so
               math.sqrt and Node._Link share postfix field form. */
            Expr *base = ex_new(p, EX_NAME, pos);
            base->text = q[0];
            base->qname = q;
            base->nqname = 1;
            for (int i = 1; i < nq; i++) {
                Expr *f = ex_new(p, EX_FIELD, pos);
                f->a = base;
                f->text = q[i];
                base = f;
            }
            e = base;
        }
        return parse_postfix(p, e);
    }
    if (t->kind == TK_LPAREN) {
        open_paren(p);
        Expr *e = parse_expr(p);
        close_paren(p);
        return parse_postfix(p, e);
    }
    if (t->kind == TK_LBRACK) {
        open_brack(p);
        Expr *e = ex_new(p, EX_ARRAY, pos);
        if (cur(p)->kind != TK_RBRACK) {
            for (;;) {
                Expr *el = parse_expr(p);
                e->list = yrealloc(e->list, (size_t)(e->nlist + 1) * sizeof *e->list);
                e->list[e->nlist++] = el;
                if (cur(p)->kind == TK_COMMA) {
                    adv(p);
                    if (cur(p)->kind == TK_RBRACK) {
                        break;
                    }
                    continue;
                }
                break;
            }
        }
        close_brack(p);
        return parse_postfix(p, e);
    }
    error(p, "expected expression");
    adv(p);
    return ex_new(p, EX_BOOL, pos);
}

static Expr *parse_unary(P *p) {
    while (p->nest > 0 && cur(p)->kind == TK_NL) {
        adv(p);
    }
    /* Operand after an operator may sit on the next line. */
    if (p->nest == 0 && cur(p)->kind == TK_NL) {
        /* Only skip when the caller is mid-expression. parse_unary is also
           the entry of a statement expression; the statement parser does not
           call it on a newline. Skipping here is safe if a newline remains,
           because a finished statement would not enter parse_unary. */
        skip_nls(p);
    }
    TkKind k = cur(p)->kind;
    if (k == TK_PLUS || k == TK_MINUS || k == TK_BANG || k == TK_TILDE || k == TK_STAR) {
        SrcPos pos = cur(p)->pos;
        adv(p);
        Expr *e = ex_new(p, k == TK_STAR ? EX_STAR : EX_UNARY, pos);
        e->op = (int)k;
        e->a = parse_unary(p);
        return e;
    }
    return parse_postfix(p, parse_primary(p));
}

static Expr *parse_prec(P *p, int min_prec) {
    Expr *left = parse_unary(p);
    for (;;) {
        if (stop_expr(p)) {
            break;
        }
        TkKind k = cur(p)->kind;
        int prec = prec_of(k);
        if (prec < min_prec) {
            break;
        }
        SrcPos pos = cur(p)->pos;
        adv(p);
        if (k == TK_QMARK) {
            Expr *mid = parse_expr(p);
            need(p, TK_COLON, "':'");
            Expr *right = parse_prec(p, prec);
            Expr *e = ex_new(p, EX_TERNARY, pos);
            e->a = left;
            e->b = mid;
            e->c = right;
            left = e;
            continue;
        }
        Expr *right = parse_prec(p, prec + 1);
        Expr *e = ex_new(p, EX_BINARY, pos);
        e->op = (int)k;
        e->a = left;
        e->b = right;
        left = e;
    }
    return left;
}

static int is_assign_op(TkKind k) {
    switch (k) {
    case TK_EQ:
    case TK_PLUS_EQ:
    case TK_MINUS_EQ:
    case TK_STAR_EQ:
    case TK_SLASH_EQ:
    case TK_PERCENT_EQ:
    case TK_SHL_EQ:
    case TK_SHR_EQ:
    case TK_AMP_EQ:
    case TK_PIPE_EQ:
    case TK_CARET_EQ:
        return 1;
    default:
        return 0;
    }
}

static int assign_base(TkKind k) {
    switch (k) {
    case TK_PLUS_EQ: return TK_PLUS;
    case TK_MINUS_EQ: return TK_MINUS;
    case TK_STAR_EQ: return TK_STAR;
    case TK_SLASH_EQ: return TK_SLASH;
    case TK_PERCENT_EQ: return TK_PERCENT;
    case TK_SHL_EQ: return TK_SHL;
    case TK_SHR_EQ: return TK_SHR;
    case TK_AMP_EQ: return TK_AMP;
    case TK_PIPE_EQ: return TK_PIPE;
    case TK_CARET_EQ: return TK_CARET;
    default: return 0;
    }
}

static Stmt *parse_block(P *p) {
    SrcPos pos = cur(p)->pos;
    need(p, TK_LBRACE, "'{'");
    Stmt *b = st_new(p, ST_BLOCK, pos);
    while (cur(p)->kind != TK_RBRACE && cur(p)->kind != TK_EOF) {
        skip_nls(p);
        if (cur(p)->kind == TK_RBRACE || cur(p)->kind == TK_EOF) {
            break;
        }
        int before = p->i;
        Stmt *s = parse_stmt(p);
        b->body = yrealloc(b->body, (size_t)(b->nbody + 1) * sizeof *b->body);
        b->body[b->nbody++] = s;
        if (p->i == before) {
            error(p, "cannot parse statement");
            adv(p);
        }
    }
    need(p, TK_RBRACE, "'}'");
    return b;
}

static void parse_params(P *p, AstParam **out, int *n) {
    *out = NULL;
    *n = 0;
    if (cur(p)->kind == TK_RPAREN) {
        return;
    }
    for (;;) {
        AstParam prm;
        memset(&prm, 0, sizeof prm);
        prm.pos = cur(p)->pos;
        if (cur(p)->kind == TK_KW_CONST) {
            prm.is_const = true;
            adv(p);
        }
        if (cur(p)->kind == TK_IDENT && cur(p)->len == 1 && cur(p)->text && cur(p)->text[0] == '_' &&
            !starts_type(cur(p)->kind)) {
            /* `_` as a whole parameter requires a type first: `i32 _`. */
        }
        prm.type = parse_type(p);
        if (cur(p)->kind == TK_IDENT) {
            Token *id = adv(p);
            prm.name = id->text;
            prm.is_discard = id->len == 1 && id->text && id->text[0] == '_';
        } else {
            error(p, "expected parameter name");
            prm.name = "_";
            prm.is_discard = true;
        }
        if (cur(p)->kind == TK_EQ) {
            adv(p);
            prm.def_expr = parse_expr(p);
        }
        *out = yrealloc(*out, (size_t)(*n + 1) * sizeof **out);
        (*out)[(*n)++] = prm;
        if (cur(p)->kind == TK_COMMA) {
            adv(p);
            if (cur(p)->kind == TK_RPAREN) {
                break;
            }
            continue;
        }
        break;
    }
}

static Stmt *parse_fn(P *p, bool extern_item) {
    SrcPos pos = cur(p)->pos;
    need(p, TK_KW_FN, "'fn'");
    Stmt *s = st_new(p, ST_FN, pos);
    s->is_extern_item = extern_item;
    if (!(cur(p)->kind == TK_IDENT || (extern_item && cur(p)->kind == TK_KW_IN))) {
        error(p, "expected function name");
        s->name = "";
    } else {
        Token *id = adv(p);
        s->name = id->text;
    }
    open_paren(p);
    parse_params(p, &s->params, &s->nparams);
    close_paren(p);
    if (!extern_item && cur(p)->kind == TK_LBRACE) {
        s->then_br = parse_block(p);
        expect_end(p);
        return s;
    }
    if (cur(p)->kind == TK_LPAREN) {
        open_paren(p);
        while (cur(p)->kind != TK_RPAREN && cur(p)->kind != TK_EOF) {
            AstType *rt = parse_type(p);
            s->result_atypes = yrealloc(s->result_atypes, (size_t)(s->nresults + 1) * sizeof *s->result_atypes);
            s->result_atypes[s->nresults++] = rt;
            if (cur(p)->kind == TK_COMMA) {
                adv(p);
                if (cur(p)->kind == TK_RPAREN) {
                    break;
                }
                continue;
            }
            break;
        }
        close_paren(p);
        s->result_written = true;
        if (s->nresults < 2) {
            error(p, "one result is not written in parentheses");
        }
    } else if (starts_type(cur(p)->kind) && cur(p)->kind != TK_LBRACE) {
        TkKind k = cur(p)->kind;
        int take = is_builtin_tok(k) || k == TK_KW_FN || k == TK_LPAREN || k == TK_IDENT;
        if (take) {
            AstType *rt = parse_type(p);
            s->result_atypes = yrealloc(s->result_atypes, sizeof *s->result_atypes);
            s->result_atypes[s->nresults++] = rt;
            s->result_written = true;
        }
    }
    if (extern_item) {
        expect_end(p);
        return s;
    }
    if (cur(p)->kind == TK_LBRACE) {
        s->then_br = parse_block(p);
        expect_end(p);
        return s;
    }
    error(p, "expected function body");
    return s;
}

static Stmt *parse_var(P *p, bool is_const) {
    SrcPos pos = cur(p)->pos;
    if (is_const) {
        /* const already consumed by caller when true and token was eaten.
           Caller passes is_const and has consumed CONST. */
    }
    Stmt *s = st_new(p, p->level == LV_TYPE ? ST_FIELD : ST_VAR, pos);
    s->is_const = is_const;
    s->atype = parse_type(p);
    if (cur(p)->kind != TK_IDENT) {
        error(p, "expected a name");
        s->name = "";
    } else {
        s->name = adv(p)->text;
    }
    if (cur(p)->kind == TK_EQ) {
        adv(p);
        s->init = parse_expr(p);
    }
    expect_end(p);
    return s;
}

static int spec_is_decl(P *p) {
    Save s = psave(p);
    p->m->diag.spec = true;
    int before = p->m->diag.spec_errors;
    AstType *t = parse_type(p);
    int ok = t && p->m->diag.spec_errors == before && cur(p)->kind == TK_IDENT;
    prestore(p, s);
    return ok;
}

static Stmt *parse_if(P *p) {
    SrcPos pos = cur(p)->pos;
    need(p, TK_KW_IF, "'if'");
    Stmt *s = st_new(p, ST_IF, pos);
    open_paren(p);
    s->cond = parse_expr(p);
    close_paren(p);
    skip_nls(p);
    s->then_br = parse_stmt(p);
    skip_nls(p);
    if (cur(p)->kind == TK_KW_ELSE) {
        adv(p);
        skip_nls(p);
        s->else_br = parse_stmt(p);
    }
    return s;
}

static Stmt *parse_while(P *p) {
    SrcPos pos = cur(p)->pos;
    need(p, TK_KW_WHILE, "'while'");
    Stmt *s = st_new(p, ST_WHILE, pos);
    open_paren(p);
    s->cond = parse_expr(p);
    close_paren(p);
    skip_nls(p);
    s->body = NULL;
    Stmt *body = parse_stmt(p);
    s->then_br = body;
    return s;
}

static Stmt *parse_for(P *p) {
    SrcPos pos = cur(p)->pos;
    need(p, TK_KW_FOR, "'for'");
    Stmt *s = st_new(p, ST_FOR, pos);
    open_paren(p);
    if (cur(p)->kind == TK_IDENT && cur(p)->text && cur(p)->len == 1 && cur(p)->text[0] == '_') {
        Save sv = psave(p);
        adv(p);
        if (cur(p)->kind == TK_KW_IN) {
            adv(p);
            s->for_in = true;
            s->for_in_discard = true;
            s->for_iter = parse_expr(p);
            close_paren(p);
            skip_nls(p);
            s->then_br = parse_stmt(p);
            return s;
        }
        prestore(p, sv);
    }
    {
        Save sv = psave(p);
        p->m->diag.spec = true;
        int before = p->m->diag.spec_errors;
        int is_decl = 0;
        if (cur(p)->kind != TK_SEMI && starts_type(cur(p)->kind)) {
            AstType *ty = parse_type(p);
            if (ty && p->m->diag.spec_errors == before && cur(p)->kind == TK_IDENT) {
                adv(p);
                if (cur(p)->kind == TK_KW_IN) {
                    is_decl = 2;
                } else {
                    is_decl = 1;
                }
            }
        }
        int errs = p->m->diag.spec_errors;
        prestore(p, sv);
        if (is_decl == 2 && errs == before) {
            s->for_in = true;
            s->for_in_decl = true;
            s->for_atype = parse_type(p);
            s->for_name = adv(p)->text;
            need(p, TK_KW_IN, "'in'");
            s->for_iter = parse_expr(p);
            close_paren(p);
            skip_nls(p);
            s->then_br = parse_stmt(p);
            return s;
        }
    }
    if (cur(p)->kind == TK_IDENT) {
        Save sv = psave(p);
        Token *id = adv(p);
        if (cur(p)->kind == TK_KW_IN) {
            s->for_in = true;
            s->for_name = id->text;
            adv(p);
            s->for_iter = parse_expr(p);
            close_paren(p);
            skip_nls(p);
            s->then_br = parse_stmt(p);
            (void)sv;
            return s;
        }
        prestore(p, sv);
    }
    if (cur(p)->kind != TK_SEMI) {
        if (spec_is_decl(p) || cur(p)->kind == TK_KW_CONST) {
            bool cst = false;
            if (cur(p)->kind == TK_KW_CONST) {
                cst = true;
                adv(p);
            }
            Stmt *d = st_new(p, ST_VAR, cur(p)->pos);
            d->is_const = cst;
            d->atype = parse_type(p);
            if (cur(p)->kind == TK_IDENT) {
                d->name = adv(p)->text;
            } else {
                error(p, "expected name");
                d->name = "";
            }
            if (cur(p)->kind == TK_EQ) {
                adv(p);
                d->init = parse_expr(p);
            }
            s->for_init = d;
        } else {
            Expr *e = parse_expr(p);
            if (is_assign_op(cur(p)->kind)) {
                Stmt *a = st_new(p, ST_ASSIGN, e->pos);
                TkKind op = cur(p)->kind;
                adv(p);
                a->lhs = yrealloc(NULL, sizeof *a->lhs);
                a->lhs[0] = e;
                a->nlhs = 1;
                a->aop = assign_base(op);
                a->rhs = yrealloc(NULL, sizeof *a->rhs);
                a->rhs[0] = parse_expr(p);
                a->nrhs = 1;
                s->for_init = a;
            } else {
                Stmt *es = st_new(p, ST_EXPR, e->pos);
                es->init = e;
                s->for_init = es;
            }
        }
    }
    need(p, TK_SEMI, "';'");
    if (cur(p)->kind != TK_SEMI) {
        s->for_cond = parse_expr(p);
    }
    need(p, TK_SEMI, "';'");
    if (cur(p)->kind != TK_RPAREN) {
        Expr *e = parse_expr(p);
        if (is_assign_op(cur(p)->kind)) {
            Stmt *a = st_new(p, ST_ASSIGN, e->pos);
            TkKind op = cur(p)->kind;
            adv(p);
            a->lhs = yrealloc(NULL, sizeof *a->lhs);
            a->lhs[0] = e;
            a->nlhs = 1;
            a->aop = assign_base(op);
            a->rhs = yrealloc(NULL, sizeof *a->rhs);
            a->rhs[0] = parse_expr(p);
            a->nrhs = 1;
            s->for_step = a;
        } else {
            Stmt *es = st_new(p, ST_EXPR, e->pos);
            es->init = e;
            s->for_step = es;
        }
    }
    close_paren(p);
    skip_nls(p);
    s->then_br = parse_stmt(p);
    return s;
}

static Stmt *parse_switch(P *p) {
    SrcPos pos = cur(p)->pos;
    need(p, TK_KW_SWITCH, "'switch'");
    Stmt *s = st_new(p, ST_SWITCH, pos);
    open_paren(p);
    s->sw_expr = parse_expr(p);
    close_paren(p);
    skip_nls(p);
    need(p, TK_LBRACE, "'{'");
    while (cur(p)->kind != TK_RBRACE && cur(p)->kind != TK_EOF) {
        skip_nls(p);
        if (cur(p)->kind == TK_RBRACE) {
            break;
        }
        CaseArm arm;
        memset(&arm, 0, sizeof arm);
        arm.pos = cur(p)->pos;
        if (cur(p)->kind == TK_KW_DEFAULT) {
            adv(p);
            arm.is_default = true;
            need(p, TK_COLON, "':'");
        } else if (cur(p)->kind == TK_KW_CASE) {
            adv(p);
            for (;;) {
                Expr *v = parse_expr(p);
                arm.vals = yrealloc(arm.vals, (size_t)(arm.nvals + 1) * sizeof *arm.vals);
                arm.vals[arm.nvals++] = v;
                if (cur(p)->kind == TK_COMMA) {
                    adv(p);
                    if (cur(p)->kind == TK_COLON) {
                        break;
                    }
                    continue;
                }
                break;
            }
            need(p, TK_COLON, "':'");
        } else {
            error(p, "expected case or default");
            adv(p);
            continue;
        }
        while (cur(p)->kind != TK_KW_CASE && cur(p)->kind != TK_KW_DEFAULT && cur(p)->kind != TK_RBRACE &&
               cur(p)->kind != TK_EOF) {
            skip_nls(p);
            if (cur(p)->kind == TK_KW_CASE || cur(p)->kind == TK_KW_DEFAULT || cur(p)->kind == TK_RBRACE ||
                cur(p)->kind == TK_EOF) {
                break;
            }
            int before = p->i;
            Stmt *st = parse_stmt(p);
            arm.body = yrealloc(arm.body, (size_t)(arm.nbody + 1) * sizeof *arm.body);
            arm.body[arm.nbody++] = st;
            if (p->i == before) {
                adv(p);
            }
        }
        s->cases = yrealloc(s->cases, (size_t)(s->ncases + 1) * sizeof *s->cases);
        s->cases[s->ncases++] = arm;
    }
    need(p, TK_RBRACE, "'}'");
    return s;
}

static Stmt *parse_return(P *p) {
    SrcPos pos = cur(p)->pos;
    need(p, TK_KW_RETURN, "'return'");
    Stmt *s = st_new(p, ST_RETURN, pos);
    TkKind k = cur(p)->kind;
    if (k == TK_NL || k == TK_SEMI || k == TK_RBRACE || k == TK_EOF || !starts_expr(k)) {
        expect_end(p);
        return s;
    }
    for (;;) {
        Expr *e = parse_expr(p);
        s->rets = yrealloc(s->rets, (size_t)(s->nrets + 1) * sizeof *s->rets);
        s->rets[s->nrets++] = e;
        if (cur(p)->kind == TK_COMMA) {
            adv(p);
            continue;
        }
        break;
    }
    expect_end(p);
    return s;
}

static Stmt *parse_import(P *p) {
    SrcPos pos = cur(p)->pos;
    need(p, TK_KW_IMPORT, "'import'");
    Stmt *s = st_new(p, ST_IMPORT, pos);
    if (cur(p)->kind == TK_STR) {
        s->imp_path = cur(p)->text;
        adv(p);
    } else {
        char buf[1024];
        size_t n = 0;
        buf[0] = 0;
        if (cur(p)->kind == TK_DOT) {
            s->imp_rel = true;
            adv(p);
            if (cur(p)->kind == TK_DOT) {
                adv(p);
                if (n + 3 < sizeof buf) {
                    memcpy(buf + n, "../", 3);
                    n += 3;
                }
            } else {
                if (n + 2 < sizeof buf) {
                    memcpy(buf + n, "./", 2);
                    n += 2;
                }
            }
            if (cur(p)->kind == TK_SLASH) {
                adv(p);
            } else {
                error(p, "expected '/' in relative import");
            }
        }
        if (cur(p)->kind != TK_IDENT && !s->imp_rel) {
            error(p, "expected module path");
        }
        int first = 1;
        while (cur(p)->kind == TK_IDENT) {
            Token *id = adv(p);
            size_t ln = id->len;
            if (!first) {
                if (n + 1 < sizeof buf) {
                    buf[n++] = '/';
                }
            }
            first = 0;
            if (n + ln < sizeof buf) {
                memcpy(buf + n, id->text, ln);
                n += ln;
            }
            if (cur(p)->kind == TK_SLASH) {
                adv(p);
                continue;
            }
            break;
        }
        buf[n] = 0;
        s->imp_path = arena_strndup(&p->m->arena, buf, n);
    }
    if (cur(p)->kind == TK_KW_AS) {
        adv(p);
        if (cur(p)->kind != TK_IDENT) {
            error(p, "expected name after as");
        } else {
            s->imp_as = adv(p)->text;
        }
    }
    expect_end(p);
    return s;
}

static Stmt *parse_type_item_struct(P *p, int is_class);

static Stmt *parse_type_body_item(P *p, int is_class) {
    skip_nls(p);
    TkKind k = cur(p)->kind;
    if (k == TK_KW_FN) {
        int saved = p->level;
        p->level = LV_TYPE;
        Stmt *fn = parse_fn(p, false);
        p->level = saved;
        return fn;
    }
    if (k == TK_KW_STRUCT || k == TK_KW_CLASS) {
        return parse_type_item_struct(p, k == TK_KW_CLASS);
    }
    if (k == TK_TILDE) {
        if (!is_class) {
            error(p, "only a class can declare a destructor");
        }
        SrcPos pos = cur(p)->pos;
        adv(p);
        Stmt *d = st_new(p, ST_DTOR, pos);
        if (cur(p)->kind != TK_IDENT) {
            error(p, "expected destructor name");
            d->name = "";
        } else {
            d->name = adv(p)->text;
        }
        open_paren(p);
        close_paren(p);
        d->then_br = parse_block(p);
        expect_end(p);
        return d;
    }
    if (k == TK_KW_CONST) {
        error(p, "fields cannot be const");
        adv(p);
    }
    return parse_var(p, false);
}

static Stmt *parse_type_item_struct(P *p, int is_class) {
    SrcPos pos = cur(p)->pos;
    adv(p); /* struct or class */
    Stmt *s = st_new(p, is_class ? ST_CLASS : ST_STRUCT, pos);
    if (cur(p)->kind != TK_IDENT) {
        error(p, "expected type name");
        s->name = "";
    } else {
        s->name = adv(p)->text;
    }
    need(p, TK_LBRACE, "'{'");
    int saved_l = p->level;
    int saved_c = p->in_class;
    p->level = LV_TYPE;
    p->in_class = is_class;
    while (cur(p)->kind != TK_RBRACE && cur(p)->kind != TK_EOF) {
        skip_nls(p);
        if (cur(p)->kind == TK_RBRACE || cur(p)->kind == TK_EOF) {
            break;
        }
        int before = p->i;
        Stmt *it = parse_type_body_item(p, is_class);
        s->body = yrealloc(s->body, (size_t)(s->nbody + 1) * sizeof *s->body);
        s->body[s->nbody++] = it;
        if (p->i == before) {
            adv(p);
        }
    }
    p->level = saved_l;
    p->in_class = saved_c;
    need(p, TK_RBRACE, "'}'");
    expect_end(p);
    return s;
}

static Stmt *parse_extern(P *p) {
    SrcPos pos = cur(p)->pos;
    need(p, TK_KW_EXTERN, "'extern'");
    Stmt *s = st_new(p, ST_EXTERN, pos);
    need(p, TK_LBRACE, "'{'");
    while (cur(p)->kind != TK_RBRACE && cur(p)->kind != TK_EOF) {
        skip_nls(p);
        if (cur(p)->kind == TK_RBRACE) {
            break;
        }
        if (cur(p)->kind != TK_KW_FN) {
            error(p, "expected function in extern");
            adv(p);
            continue;
        }
        Stmt *fn = parse_fn(p, true);
        s->body = yrealloc(s->body, (size_t)(s->nbody + 1) * sizeof *s->body);
        s->body[s->nbody++] = fn;
    }
    need(p, TK_RBRACE, "'}'");
    expect_end(p);
    return s;
}

static Stmt *parse_assign_or_expr(P *p) {
    Expr *e = parse_expr(p);
    if (cur(p)->kind == TK_COMMA || is_assign_op(cur(p)->kind)) {
        Stmt *s = st_new(p, ST_ASSIGN, e->pos);
        s->lhs = yrealloc(NULL, sizeof *s->lhs);
        s->lhs[0] = e;
        s->nlhs = 1;
        while (cur(p)->kind == TK_COMMA) {
            adv(p);
            Expr *n = parse_expr(p);
            s->lhs = yrealloc(s->lhs, (size_t)(s->nlhs + 1) * sizeof *s->lhs);
            s->lhs[s->nlhs++] = n;
        }
        if (!is_assign_op(cur(p)->kind)) {
            error(p, "expected assignment");
            expect_end(p);
            return s;
        }
        TkKind op = cur(p)->kind;
        adv(p);
        if (s->nlhs > 1 && op != TK_EQ) {
            error(p, "compound assignment has one left-hand side");
        }
        s->aop = assign_base(op);
        for (;;) {
            Expr *r = parse_expr(p);
            s->rhs = yrealloc(s->rhs, (size_t)(s->nrhs + 1) * sizeof *s->rhs);
            s->rhs[s->nrhs++] = r;
            if (cur(p)->kind == TK_COMMA) {
                adv(p);
                continue;
            }
            break;
        }
        expect_end(p);
        return s;
    }
    Stmt *s = st_new(p, ST_EXPR, e->pos);
    s->init = e;
    expect_end(p);
    return s;
}

static Stmt *parse_stmt(P *p) {
    skip_nls(p);
    TkKind k = cur(p)->kind;
    if (k == TK_SEMI) {
        SrcPos pos = cur(p)->pos;
        adv(p);
        return st_new(p, ST_EMPTY, pos);
    }
    if (k == TK_LBRACE) {
        return parse_block(p);
    }
    if (k == TK_KW_IF) {
        return parse_if(p);
    }
    if (k == TK_KW_WHILE) {
        return parse_while(p);
    }
    if (k == TK_KW_FOR) {
        return parse_for(p);
    }
    if (k == TK_KW_SWITCH) {
        return parse_switch(p);
    }
    if (k == TK_KW_RETURN) {
        return parse_return(p);
    }
    if (k == TK_KW_BREAK) {
        SrcPos pos = cur(p)->pos;
        adv(p);
        Stmt *s = st_new(p, ST_BREAK, pos);
        expect_end(p);
        return s;
    }
    if (k == TK_KW_CONTINUE) {
        SrcPos pos = cur(p)->pos;
        adv(p);
        Stmt *s = st_new(p, ST_CONTINUE, pos);
        expect_end(p);
        return s;
    }
    if (p->level == LV_MOD && k == TK_KW_IMPORT) {
        return parse_import(p);
    }
    if (p->level == LV_MOD && k == TK_KW_USING) {
        SrcPos pos = cur(p)->pos;
        adv(p);
        Stmt *s = st_new(p, ST_USING, pos);
        if (cur(p)->kind != TK_IDENT) {
            error(p, "expected alias name");
            s->name = "";
        } else {
            s->name = adv(p)->text;
        }
        need(p, TK_EQ, "'='");
        s->atype = parse_type(p);
        expect_end(p);
        return s;
    }
    if ((p->level == LV_MOD || p->level == LV_TYPE) && (k == TK_KW_STRUCT || k == TK_KW_CLASS)) {
        return parse_type_item_struct(p, k == TK_KW_CLASS);
    }
    if (p->level == LV_MOD && k == TK_KW_EXTERN) {
        return parse_extern(p);
    }
    if (k == TK_KW_FN && cur(p)->kind == TK_KW_FN) {
        Save sv = psave(p);
        adv(p);
        int is_def = cur(p)->kind == TK_IDENT;
        if (is_def) {
            Token *id = cur(p);
            (void)id;
            /* look at token after name */
            int i = p->i + 1;
            while (p->nest > 0 && i < p->n && p->ts[i].kind == TK_NL) {
                i++;
            }
            if (i < p->n && p->ts[i].kind == TK_LPAREN) {
                prestore(p, sv);
                if (p->level == LV_FN) {
                    error(p, "nested function");
                    /* still parse to recover */
                }
                return parse_fn(p, false);
            }
        }
        prestore(p, sv);
    }
    if (k == TK_KW_CONST || spec_is_decl(p)) {
        bool cst = false;
        if (cur(p)->kind == TK_KW_CONST) {
            cst = true;
            adv(p);
        }
        if (p->level == LV_FN && cur(p)->kind == TK_KW_FN) {
            Save sv = psave(p);
            /* const fn ... is not a thing; fall through if it doesn't parse as decl */
            prestore(p, sv);
        }
        return parse_var(p, cst);
    }
    return parse_assign_or_expr(p);
}

int parse_module(Module *m, const char *src, size_t n) {
    TokBuf buf;
    memset(&buf, 0, sizeof buf);
    int lx = lex_source(m->path ? m->path : m->name, src, n, &m->arena, &m->diag, &buf);
    (void)lx;
    P p;
    memset(&p, 0, sizeof p);
    p.m = m;
    p.ts = buf.toks;
    p.n = buf.n;
    p.level = LV_MOD;
    while (cur(&p)->kind != TK_EOF) {
        skip_nls(&p);
        if (cur(&p)->kind == TK_EOF) {
            break;
        }
        int before = p.i;
        Stmt *s = parse_stmt(&p);
        m->stmts = yrealloc(m->stmts, (size_t)(m->nstmts + 1) * sizeof *m->stmts);
        m->stmts[m->nstmts++] = s;
        if (p.i == before) {
            error(&p, "stalled while parsing");
            adv(&p);
        }
        if (m->diag.nerror > 40) {
            error(&p, "too many errors");
            break;
        }
    }
    tokbuf_free(&buf);
    return m->diag.nerror ? -1 : 0;
}
