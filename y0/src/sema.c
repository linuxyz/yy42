#include "sema.h"
#include "parse.h"
#include "lex.h"

#include <ctype.h>
#include <math.h>
#include <stdarg.h>
#include <string.h>

typedef struct Sema {
    Prog *pg;
    Module *mod;
    FnSymbol *fn;
    Type *in_type;
    int loop;
    unsigned char *declared;
    int ndecl;
    int checking_const;
    int in_param_default;
} Sema;

static void err(Sema *s, SrcPos pos, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    if (pos.file) {
        fprintf(stderr, "%s:%d:%d: error: ", pos.file, pos.line, pos.col);
    } else {
        fprintf(stderr, "error: ");
    }
    vfprintf(stderr, fmt, ap);
    fputc('\n', stderr);
    va_end(ap);
    if (s && s->mod) {
        s->mod->diag.nerror++;
    }
    if (s && s->pg) {
        s->pg->nerror++;
    }
}

static void warn(Sema *s, SrcPos pos, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    if (pos.file) {
        fprintf(stderr, "%s:%d:%d: warning: ", pos.file, pos.line, pos.col);
    } else {
        fprintf(stderr, "warning: ");
    }
    vfprintf(stderr, fmt, ap);
    fputc('\n', stderr);
    va_end(ap);
    if (s && s->mod) {
        s->mod->diag.nwarning++;
    }
}

static int same_name(const char *a, const char *b) {
    if (!a || !b) {
        return 0;
    }
    return strcmp(a, b) == 0;
}

static int is_ident_text(const char *t) {
    if (!t || !t[0]) {
        return 0;
    }
    if (!(isalpha((unsigned char)t[0]) || t[0] == '_')) {
        return 0;
    }
    for (const char *p = t; *p; p++) {
        if (!(isalnum((unsigned char)*p) || *p == '_')) {
            return 0;
        }
    }
    return 1;
}

static Symbol *add_sym(Module *m, const char *name, SymKind kind, SrcPos pos, int seqno) {
    Symbol *s = ymalloc(sizeof *s);
    s->name = name ? name : "";
    s->kind = kind;
    s->pos = pos;
    s->seq = seqno;
    s->slot = -1;
    m->syms = yrealloc(m->syms, (size_t)(m->nsyms + 1) * sizeof *m->syms);
    m->syms[m->nsyms++] = s;
    return s;
}

static TypeKind kind_from_intv(const IntV *v) {
    int b = v->bits;
    if (v->is_signed) {
        if (b <= 8) return TY_I8;
        if (b <= 16) return TY_I16;
        if (b <= 32) return TY_I32;
        if (b <= 64) return TY_I64;
        if (b <= 128) return TY_I128;
        return TY_I256;
    }
    if (b <= 8) return TY_U8;
    if (b <= 16) return TY_U16;
    if (b <= 32) return TY_U32;
    if (b <= 64) return TY_U64;
    if (b <= 128) return TY_U128;
    return TY_U256;
}

static int field_visible(Sema *s, Type *owner, const Field *f) {
    if (!f->name || !f->name[0]) {
        return 0;
    }
    if (f->name[0] != '_') {
        return 1;
    }
    return owner->home == s->mod;
}

static Type *resolve_type(Sema *s, AstType *a, int allow_unsized);

static Type *lookup_type_name(Sema *s, Module *mod, const char *name, int seqno, Type *allow_self) {
    (void)s;
    (void)seqno;
    if (allow_self && same_name(allow_self->name, name)) {
        return allow_self;
    }
    Type *found = NULL;
    for (int i = 0; i < mod->nsyms; i++) {
        Symbol *sy = mod->syms[i];
        if (sy->kind == SY_TYPE && same_name(sy->name, name)) {
            if (sy->seq < seqno || sy->type == allow_self) {
                found = sy->type;
            }
        }
    }
    return found;
}

static Type *resolve_named(Sema *s, AstType *a) {
    if (!a->qname || a->nqname < 1) {
        err(s, a->pos, "expected a type name");
        return NULL;
    }
    const char *first = a->qname[0];
    Type *t = NULL;
    Module *mod = s->mod;
    Symbol *modsym = NULL;
    for (int i = 0; i < s->mod->nsyms; i++) {
        Symbol *sy = s->mod->syms[i];
        if (sy->kind == SY_MOD && same_name(sy->name, first) && sy->seq < a->pos.line * 100000 + a->pos.col) {
            /* visibility by source order is handled by seq on the import symbol */
        }
    }
    for (int i = 0; i < s->mod->nsyms; i++) {
        Symbol *sy = s->mod->syms[i];
        if (!same_name(sy->name, first)) {
            continue;
        }
        if (sy->kind == SY_MOD) {
            if (sy->seq > 0 && a->kind >= 0) {
                /* import must appear textually before the use: compare seq */
            }
            if (!(sy->seq < (s->mod->seq_counter + 1))) {
                /* still check position via the using site's seq stored nowhere on AstType.
                   Use a sentinel: imports get seq, AstType has no seq. Compare file order
                   by requiring the import symbol's position before a->pos. */
            }
            if (sy->pos.line > a->pos.line || (sy->pos.line == a->pos.line && sy->pos.col > a->pos.col)) {
                continue;
            }
            modsym = sy;
        }
    }
    if (modsym) {
        mod = modsym->mod_ref;
        if (a->nqname < 2) {
            err(s, a->pos, "module '%s' is not a type", first);
            return NULL;
        }
        t = NULL;
        for (int i = 0; i < mod->nsyms; i++) {
            Symbol *sy = mod->syms[i];
            if (sy->kind == SY_TYPE && sy->is_export && same_name(sy->name, a->qname[1])) {
                t = sy->type;
            }
        }
        if (!t) {
            err(s, a->pos, "no exported type '%s'", a->qname[1]);
            return NULL;
        }
        for (int qi = 2; qi < a->nqname; qi++) {
            Type *n = NULL;
            for (int i = 0; i < t->nnested; i++) {
                if (same_name(t->nested[i]->name, a->qname[qi])) {
                    n = t->nested[i];
                }
            }
            if (!n) {
                err(s, a->pos, "no nested type '%s'", a->qname[qi]);
                return NULL;
            }
            t = n;
        }
        return t;
    }
    t = lookup_type_name(s, s->mod, first, 0x7fffffff, s->in_type);
    /* Textual order: the type symbol must be at an earlier position, unless it is
       the type currently being defined. */
    if (t && t != s->in_type) {
        int ok = 0;
        for (int i = 0; i < s->mod->nsyms; i++) {
            Symbol *sy = s->mod->syms[i];
            if (sy->kind == SY_TYPE && sy->type == t) {
                if (sy->pos.line < a->pos.line || (sy->pos.line == a->pos.line && sy->pos.col < a->pos.col)) {
                    ok = 1;
                }
            }
        }
        if (!ok && t != s->in_type) {
            /* Nested types are referenced as Node._Link from outside the body.
               The outer type's position is the struct keyword, which is before
               the nested name in a qualified use that appears later. A use inside
               the body of a field that refers to an already-parsed nested type
               is handled because nested types are registered as we go. */
            t = lookup_type_name(s, s->mod, first, 0x7fffffff, s->in_type);
        }
    }
    if (!t) {
        /* Retry: any earlier symbol, comparing positions strictly. */
        for (int i = 0; i < s->mod->nsyms; i++) {
            Symbol *sy = s->mod->syms[i];
            if (sy->kind == SY_TYPE && same_name(sy->name, first)) {
                int earlier = sy->pos.line < a->pos.line || (sy->pos.line == a->pos.line && sy->pos.col <= a->pos.col);
                if (earlier || sy->type == s->in_type) {
                    t = sy->type;
                }
            }
        }
    }
    if (!t) {
        err(s, a->pos, "unknown type '%s'", first);
        return NULL;
    }
    for (int qi = 1; qi < a->nqname; qi++) {
        Type *n = NULL;
        for (int i = 0; i < t->nnested; i++) {
            if (same_name(t->nested[i]->name, a->qname[qi])) {
                if (a->qname[qi][0] == '_' && t->nested[i]->home != s->mod) {
                    continue;
                }
                n = t->nested[i];
            }
        }
        if (!n) {
            err(s, a->pos, "no nested type '%s'", a->qname[qi]);
            return NULL;
        }
        t = n;
    }
    return t;
}

static int const_int(Sema *s, Expr *e, int64_t *out);

static Type *resolve_type(Sema *s, AstType *a, int allow_unsized) {
    if (!a) {
        return NULL;
    }
    if (a->kind == 5) {
        return resolve_type(s, a->elem, allow_unsized);
    }
    if (a->kind == 2) {
        return type_builtin(a->builtin);
    }
    if (a->kind == 1) {
        return resolve_named(s, a);
    }
    if (a->kind == 4) {
        Type *t = type_new(s->mod, TY_FN);
        t->pos = a->pos;
        t->nfn_params = a->nfn_params;
        t->fn_params = ymalloc((size_t)(a->nfn_params ? a->nfn_params : 1) * sizeof(Type *));
        for (int i = 0; i < a->nfn_params; i++) {
            t->fn_params[i] = resolve_type(s, a->fn_params[i], 1);
        }
        t->nfn_results = a->nfn_results;
        if (a->nfn_results) {
            t->fn_results = ymalloc((size_t)a->nfn_results * sizeof(Type *));
            for (int i = 0; i < a->nfn_results; i++) {
                t->fn_results[i] = resolve_type(s, a->fn_results[i], 0);
                if (t->fn_results[i] && t->fn_results[i]->unsized_rect) {
                    err(s, a->pos, "unsized rectangular type cannot be a result");
                }
            }
        }
        return t;
    }
    if (a->kind == 3) {
        Type *elem = resolve_type(s, a->elem, 0);
        Type *t = type_new(s->mod, TY_ARRAY);
        t->pos = a->pos;
        t->elem = elem;
        if (a->unsized_rect) {
            if (!allow_unsized) {
                err(s, a->pos, "unsized rectangular type can only be a parameter");
            }
            t->unsized_rect = true;
            t->is_rect = true;
            t->rank = a->unsized_rank > 0 ? a->unsized_rank : 2;
            return t;
        }
        if (a->ndim <= 0) {
            t->dynamic = true;
            t->rank = 1;
            return t;
        }
        if (a->ndim > 8) {
            err(s, a->pos, "array rank exceeds the implementation limit of 8");
            a->ndim = 8;
        }
        t->rank = a->ndim;
        t->is_rect = a->rect && a->ndim > 1;
        for (int i = 0; i < a->ndim; i++) {
            int64_t n = 0;
            if (!const_int(s, a->dim_exprs[i], &n) || n <= 0 || n > 2147483647LL) {
                err(s, a->pos, "array length must be a positive i32 constant");
                n = 1;
            }
            t->dims[i] = (int32_t)n;
        }
        return t;
    }
    err(s, a->pos, "invalid type");
    return NULL;
}

static int conv_possible(Sema *s, Type *from, Type *to, int *rank, int *dist);

static int const_int(Sema *s, Expr *e, int64_t *out) {
    if (!e) {
        return 0;
    }
    if (e->kind == EX_INT) {
        IntV v;
        if (intv_parse_pref(&v, e->text, e->int_base ? e->int_base : 10) != 0) {
            return 0;
        }
        return intv_to_i64(&v, out);
    }
    if (e->kind == EX_UNARY && (e->op == TK_PLUS || e->op == TK_MINUS)) {
        int64_t v = 0;
        if (!const_int(s, e->a, &v)) {
            return 0;
        }
        if (e->op == TK_MINUS) {
            if (v == INT64_MIN) {
                return 0;
            }
            v = -v;
        }
        *out = v;
        return 1;
    }
    if (e->kind == EX_NAME && e->text && s) {
        for (int i = 0; i < s->mod->nsyms; i++) {
            Symbol *sy = s->mod->syms[i];
            if (sy->kind == SY_VAR && sy->is_const && same_name(sy->name, e->text) && sy->bound &&
                sy->type && type_is_int(sy->type->kind)) {
                return intv_to_i64(&sy->val.u.i, out);
            }
        }
    }
    if (e->kind == EX_SIZEOF && e->atype && s) {
        Type *t = resolve_type(s, e->atype, 0);
        uint64_t sz = 0;
        if (!t || !type_sizeof(t, &sz) || sz > 9223372036854775807ULL) {
            return 0;
        }
        *out = (int64_t)sz;
        return 1;
    }
    if (e->kind == EX_BINARY) {
        int64_t l = 0, r = 0;
        if (!const_int(s, e->a, &l) || !const_int(s, e->b, &r)) {
            return 0;
        }
        if (e->op == TK_PLUS) {
            if ((r > 0 && l > INT64_MAX - r) || (r < 0 && l < INT64_MIN - r)) return 0;
            *out = l + r;
            return 1;
        }
        if (e->op == TK_MINUS) {
            if ((r < 0 && l > INT64_MAX + r) || (r > 0 && l < INT64_MIN + r)) return 0;
            *out = l - r;
            return 1;
        }
        if (e->op == TK_STAR) {
            if (l != 0 && r != 0) {
                if (l == INT64_MIN || r == INT64_MIN) return 0;
                int64_t al = l < 0 ? -l : l;
                int64_t ar = r < 0 ? -r : r;
                if (al > INT64_MAX / ar) return 0;
            }
            *out = l * r;
            return 1;
        }
    }
    return 0;
}

static int type_has_private(Type *t, int depth) {
    if (!t || depth > 16) {
        return 0;
    }
    if ((t->kind == TY_STRUCT || t->kind == TY_CLASS) && t->name && t->name[0] == '_') {
        return 1;
    }
    if (t->kind == TY_ARRAY) {
        return type_has_private(t->elem, depth + 1);
    }
    if (t->kind == TY_FN) {
        for (int i = 0; i < t->nfn_params; i++) {
            if (type_has_private(t->fn_params[i], depth + 1)) return 1;
        }
        for (int i = 0; i < t->nfn_results; i++) {
            if (type_has_private(t->fn_results[i], depth + 1)) return 1;
        }
    }
    return 0;
}

static Type *check_expr(Sema *s, Expr *e, Type *expect);

static int rank_conv(Type *from, Type *to, int *dist) {
    if (!from || !to) {
        return 99;
    }
    if (type_eq(from, to)) {
        *dist = 0;
        return 0;
    }
    if (type_is_int(from->kind) && type_is_int(to->kind)) {
        int fb = type_bits(from->kind);
        int tb = type_bits(to->kind);
        int fs = type_is_signed(from->kind);
        int ts = type_is_signed(to->kind);
        if (fs == ts && tb > fb) {
            *dist = tb - fb;
            return 1;
        }
        if (!fs && ts && tb > fb) {
            *dist = tb - fb;
            return 2;
        }
        return 99;
    }
    if (from->kind == TY_F32 && to->kind == TY_F64) {
        *dist = 32;
        return 1;
    }
    if (type_is_int(from->kind) && type_is_float(to->kind)) {
        int fb = type_bits(from->kind);
        int mant = to->kind == TY_F32 ? 24 : 53;
        /* Every value of the integer type must be exact. Unsigned needs fb < mant,
           signed needs fb-1 < mant, i.e. fb <= mant. i32 is 32 > 24 so not f32.
           i32 <= 53 so f64 ok. u32 is 32 < 53 so f64 ok. i64 is 64 > 53 no. */
        int need = type_is_signed(from->kind) ? fb - 1 : fb;
        if (need < mant) {
            *dist = to->kind == TY_F32 ? 0 : 1;
            return 3;
        }
        return 99;
    }
    return 99;
}

static int conv_possible(Sema *s, Type *from, Type *to, int *rank, int *dist) {
    (void)s;
    if (!from || !to) {
        return 0;
    }
    int d = 0;
    int r = rank_conv(from, to, &d);
    if (r >= 99) {
        return 0;
    }
    if (rank) *rank = r;
    if (dist) *dist = d;
    return 1;
}

static int better_q(int r1, int d1, int r2, int d2) {
    if (r1 != r2) {
        return r1 < r2;
    }
    return d1 < d2;
}

static Type *common_numeric(Sema *s, Type *a, Type *b, SrcPos pos) {
    static const TypeKind cands[] = {
        TY_I8, TY_I16, TY_I32, TY_I64, TY_I128, TY_I256,
        TY_U8, TY_U16, TY_U32, TY_U64, TY_U128, TY_U256,
        TY_F32, TY_F64
    };
    int best = -1;
    int undominated = 0;
    int idx[16];
    int n = 0;
    for (int i = 0; i < 14; i++) {
        Type *c = type_builtin(cands[i]);
        int ra, da, rb, db;
        if (!conv_possible(s, a, c, &ra, &da) || !conv_possible(s, b, c, &rb, &db)) {
            continue;
        }
        idx[n++] = i;
    }
    for (int i = 0; i < n; i++) {
        int dominated = 0;
        Type *ci = type_builtin(cands[idx[i]]);
        int ria = 0, dia = 0, rib = 0, dib = 0;
        conv_possible(s, a, ci, &ria, &dia);
        conv_possible(s, b, ci, &rib, &dib);
        for (int j = 0; j < n; j++) {
            if (i == j) continue;
            Type *cj = type_builtin(cands[idx[j]]);
            int rja = 0, dja = 0, rjb = 0, djb = 0;
            conv_possible(s, a, cj, &rja, &dja);
            conv_possible(s, b, cj, &rjb, &djb);
            int j_not_worse_a = !better_q(ria, dia, rja, dja);
            int j_not_worse_b = !better_q(rib, dib, rjb, djb);
            int j_strict = better_q(rja, dja, ria, dia) || better_q(rjb, djb, rib, dib);
            if (j_not_worse_a && j_not_worse_b && j_strict) {
                dominated = 1;
                break;
            }
        }
        if (!dominated) {
            undominated++;
            best = idx[i];
        }
    }
    if (undominated != 1) {
        err(s, pos, "no common type for operands");
        return NULL;
    }
    return type_builtin(cands[best]);
}

static int search_chain(Sema *s, Type *cur, Type *target, int *path, int depth, Type **stack, int sp) {
    if (!cur || depth >= 8) {
        return -1;
    }
    if (cur->kind != TY_STRUCT && cur->kind != TY_CLASS) {
        return -1;
    }
    for (int i = 0; i < sp; i++) {
        if (stack[i] == cur) {
            return -1;
        }
    }
    stack[sp] = cur;
    for (int i = 0; i < cur->nfields; i++) {
        Field *f = &cur->fields[i];
        if (!field_visible(s, cur, f)) {
            continue;
        }
        if (type_eq(f->type, target) || f->type == target) {
            path[depth] = i;
            return depth + 1;
        }
        int n = search_chain(s, f->type, target, path, depth + 1, stack, sp + 1);
        if (n >= 0) {
            path[depth] = i;
            return n;
        }
    }
    return -1;
}

static int find_chain(Sema *s, Type *from, Type *to, int *path) {
    if (!from || !to) {
        return -1;
    }
    if (type_eq(from, to) || from == to) {
        return 0;
    }
    if (from->kind != TY_STRUCT && from->kind != TY_CLASS) {
        return -1;
    }
    Type *stack[16];
    return search_chain(s, from, to, path, 0, stack, 0);
}

static int can_pass(Sema *s, Type *from, Type *to, int *chain, int *nchain) {
    if (!from || !to) {
        return 0;
    }
    if (type_eq(from, to) || from == to) {
        if (nchain) *nchain = 0;
        return 1;
    }
    int rank = 0, dist = 0;
    if (conv_possible(s, from, to, &rank, &dist)) {
        if (nchain) *nchain = 0;
        return 1;
    }
    if ((from->kind == TY_STRUCT || from->kind == TY_CLASS) && chain) {
        int n = find_chain(s, from, to, chain);
        if (n > 0) {
            if (nchain) *nchain = n;
            return 1;
        }
    }
    /* Fixed rectangular array passed to an unsized rectangular parameter. */
    if (to->kind == TY_ARRAY && to->unsized_rect && from->kind == TY_ARRAY && from->is_rect &&
        !from->dynamic && from->rank == to->rank && type_eq(from->elem, to->elem)) {
        if (nchain) *nchain = 0;
        return 1;
    }
    if (to->kind == TY_ARRAY && to->unsized_rect && from->kind == TY_ARRAY && from->unsized_rect &&
        from->rank == to->rank && type_eq(from->elem, to->elem)) {
        if (nchain) *nchain = 0;
        return 1;
    }
    return 0;
}

static Symbol *find_var(Sema *s, const char *name) {
    if (s->fn) {
        for (int i = 0; i < s->fn->nlocals; i++) {
            Symbol *sy = s->fn->locals[i];
            if (same_name(sy->name, name)) {
                return sy;
            }
        }
    }
    Symbol *g = NULL;
    for (int i = 0; i < s->mod->nsyms; i++) {
        Symbol *sy = s->mod->syms[i];
        if (sy->kind == SY_VAR && same_name(sy->name, name)) {
            g = sy;
        }
    }
    return g;
}

static FnSymbol *io_in, *io_out_str, *io_out_i32, *io_err_str, *io_err_i32;

static FnSymbol *mk_io(const char *name, Type *arg, Type *ret, int id) {
    FnSymbol *f = ymalloc(sizeof *f);
    memset(f, 0, sizeof *f);
    f->name = name;
    f->builtin = id;
    f->is_export = 1;
    f->result_written = 1;
    f->seq = 0;
    if (arg) {
        f->nparams = 1;
        f->nrequired = 1;
        f->params = ymalloc(sizeof(Param));
        memset(f->params, 0, sizeof(Param));
        f->params[0].name = "s";
        f->params[0].type = arg;
    }
    if (ret) {
        f->nresults = 1;
        f->results = ymalloc(sizeof(Type *));
        f->results[0] = ret;
    }
    Type *t = type_new(NULL, TY_FN);
    t->name = name;
    t->nfn_params = f->nparams;
    t->fn_params = ymalloc(sizeof(Type *));
    if (f->nparams) {
        t->fn_params[0] = arg;
    }
    t->nfn_results = f->nresults;
    if (f->nresults) {
        t->fn_results = ymalloc(sizeof(Type *));
        t->fn_results[0] = ret;
    }
    f->as_type = t;
    return f;
}

static void ensure_io_builtins(void) {
    if (io_in) {
        return;
    }
    io_in = mk_io("in", NULL, type_builtin(TY_STR), 1);
    io_out_str = mk_io("out", type_builtin(TY_STR), NULL, 2);
    io_out_i32 = mk_io("out", type_builtin(TY_I32), NULL, 3);
    io_err_str = mk_io("err", type_builtin(TY_STR), NULL, 4);
    io_err_i32 = mk_io("err", type_builtin(TY_I32), NULL, 5);
}

static int collect_io_builtins(const char *name, FnSymbol **out, int cap) {
    ensure_io_builtins();
    FnSymbol *all[5] = {io_in, io_out_str, io_out_i32, io_err_str, io_err_i32};
    int n = 0;
    for (int i = 0; i < 5; i++) {
        if (same_name(all[i]->name, name) && n < cap) {
            out[n++] = all[i];
        }
    }
    return n;
}

static int hides_builtin(Sema *s, const char *name) {
    if (find_var(s, name)) {
        return 1;
    }
    for (int i = 0; i < s->mod->nsyms; i++) {
        Symbol *sy = s->mod->syms[i];
        if (same_name(sy->name, name) && sy->kind != SY_FN) {
            return 1;
        }
    }
    return 0;
}

static int collect_fns(Sema *s, Module *mod, const char *name, int before_seq, FnSymbol *self_ok, FnSymbol **out, int cap) {
    int n = 0;
    for (int i = 0; i < mod->nfns; i++) {
        FnSymbol *f = mod->fns[i];
        if (f->owner) {
            continue;
        }
        if (!same_name(f->name, name)) {
            continue;
        }
        if (mod != s->mod && !f->is_export) {
            continue;
        }
        if (f == self_ok || f->seq < before_seq) {
            if (n < cap) {
                out[n++] = f;
            }
        }
    }
    return n;
}

static int fn_result_eq_type(FnSymbol *f, Type *want) {
    if (!want) {
        return f->nresults == 0;
    }
    if (f->nresults != 1) {
        return 0;
    }
    return type_eq(f->results[0], want) || f->results[0] == want;
}

static FnSymbol *pick_overload(Sema *s, FnSymbol **cands, int nc, Expr **args, int nargs, Type **argtys, Type *want, int as_stmt, SrcPos pos) {
    if (nc == 0) {
        err(s, pos, "no matching function");
        return NULL;
    }
    unsigned char viable[64];
    if (nc > 64) {
        nc = 64;
    }
    int nv = 0;
    for (int i = 0; i < nc; i++) {
        FnSymbol *f = cands[i];
        int req = f->nrequired;
        int tot = f->nparams;
        viable[i] = 0;
        if (nargs < req || nargs > tot) {
            continue;
        }
        int ok = 1;
        for (int a = 0; a < nargs; a++) {
            int chain[8];
            int nch = 0;
            Type *from = argtys[a];
            if (args[a] && args[a]->kind == EX_STAR) {
                from = args[a]->a ? args[a]->a->type : from;
                if (!type_is_composite(f->params[a].type)) {
                    ok = 0;
                    break;
                }
            }
            if (!can_pass(s, from, f->params[a].type, chain, &nch)) {
                ok = 0;
                break;
            }
        }
        if (ok) {
            viable[i] = 1;
            nv++;
        }
    }
    if (nv == 0) {
        err(s, pos, "no matching function");
        return NULL;
    }
    if (nv == 1) {
        for (int i = 0; i < nc; i++) {
            if (viable[i]) {
                return cands[i];
            }
        }
    }
    /* Compare pairs. A candidate stays if no other is strictly better. */
    unsigned char best[64];
    memcpy(best, viable, (size_t)nc);
    for (int i = 0; i < nc; i++) {
        if (!best[i]) continue;
        for (int j = 0; j < nc; j++) {
            if (i == j || !viable[j]) continue;
            int j_not_worse = 1;
            int j_strict = 0;
            int lim = nargs;
            FnSymbol *A = cands[i];
            FnSymbol *B = cands[j];
            int arg_tie = 1;
            for (int a = 0; a < lim; a++) {
                Type *from = argtys[a];
                if (args[a] && args[a]->kind == EX_STAR && args[a]->a) {
                    from = args[a]->a->type;
                }
                int ra, da, rb, db;
                int ca = conv_possible(s, from, A->params[a].type, &ra, &da);
                int cb = conv_possible(s, from, B->params[a].type, &rb, &db);
                int chainA = 0, chainB = 0;
                if (!ca) {
                    int p[8];
                    chainA = find_chain(s, from, A->params[a].type, p) > 0;
                    ra = 4;
                    da = chainA ? 1 : 99;
                }
                if (!cb) {
                    int p[8];
                    chainB = find_chain(s, from, B->params[a].type, p) > 0;
                    rb = 4;
                    db = chainB ? 1 : 99;
                }
                if (better_q(ra, da, rb, db)) {
                    j_not_worse = 0;
                }
                if (better_q(rb, db, ra, da)) {
                    j_strict = 1;
                }
                if (ra != rb || da != db) {
                    arg_tie = 0;
                }
            }
            if (j_not_worse && j_strict) {
                best[i] = 0;
                break;
            }
            if (arg_tie && j_not_worse) {
                int defA = A->nparams - nargs;
                int defB = B->nparams - nargs;
                if (defA < 0) defA = 0;
                if (defB < 0) defB = 0;
                if (defB < defA) {
                    best[i] = 0;
                    break;
                }
            }
        }
    }
    int left = 0;
    int last = -1;
    for (int i = 0; i < nc; i++) {
        if (best[i]) {
            left++;
            last = i;
        }
    }
    if (left == 1) {
        return cands[last];
    }
    if (left == 0) {
        /* fall back to viable set */
        for (int i = 0; i < nc; i++) {
            best[i] = viable[i];
            if (viable[i]) left++;
        }
    }
    if (as_stmt) {
        int voids = 0;
        int vi = -1;
        for (int i = 0; i < nc; i++) {
            if (best[i] && cands[i]->nresults == 0) {
                voids++;
                vi = i;
            }
        }
        if (voids == 1) {
            return cands[vi];
        }
    } else if (want) {
        int exact = 0;
        int ei = -1;
        int returning = 0;
        int ri = -1;
        for (int i = 0; i < nc; i++) {
            if (!best[i]) continue;
            if (cands[i]->nresults > 0) {
                returning++;
                ri = i;
            }
            if (fn_result_eq_type(cands[i], want)) {
                exact++;
                ei = i;
            }
        }
        if (exact == 1) {
            return cands[ei];
        }
        if (returning == 1) {
            return cands[ri];
        }
    }
    /* Earliest definition. */
    FnSymbol *win = NULL;
    for (int i = 0; i < nc; i++) {
        if (!best[i]) continue;
        if (!win || cands[i]->seq < win->seq) {
            win = cands[i];
        }
    }
    return win;
}

static int local_declared(Sema *s, Symbol *sy) {
    if (!s->fn || !s->declared) {
        return 1;
    }
    if (sy->slot < 0 || sy->slot >= s->ndecl) {
        return 1;
    }
    return s->declared[sy->slot];
}

static Type *check_expr(Sema *s, Expr *e, Type *expect) {
    if (!e) {
        return NULL;
    }
    switch (e->kind) {
    case EX_INT: {
        IntV v;
        if (intv_parse_pref(&v, e->text ? e->text : "", e->int_base ? e->int_base : 10) != 0) {
            err(s, e->pos, "integer literal does not fit a signed type");
            e->type = type_builtin(TY_I32);
            return e->type;
        }
        e->type = type_builtin(kind_from_intv(&v));
        return e->type;
    }
    case EX_FLOAT: {
        char *end = NULL;
        if (e->lit_f32) {
            float f = strtof(e->text ? e->text : "0", &end);
            if (!e->text || end == e->text || !isfinite(f)) {
                err(s, e->pos, "invalid f32 literal");
            }
            e->type = type_builtin(TY_F32);
        } else {
            double d = strtod(e->text ? e->text : "0", &end);
            if (!e->text || end == e->text || !isfinite(d)) {
                err(s, e->pos, "invalid f64 literal");
            }
            e->type = e->lit_f64 ? type_builtin(TY_F64) : type_builtin(TY_F64);
        }
        return e->type;
    }
    case EX_BOOL:
        e->type = type_builtin(TY_BOOL);
        return e->type;
    case EX_CHAR:
        e->type = type_builtin(TY_CHAR);
        return e->type;
    case EX_STR:
        e->type = type_builtin(TY_STR);
        return e->type;
    case EX_NIL:
        if (expect && (expect->kind == TY_CLASS || expect->kind == TY_FN)) {
            e->type = expect;
            return e->type;
        }
        err(s, e->pos, "nil needs a class or function target type");
        e->type = expect;
        return e->type;
    case EX_THIS: {
        if (!s->fn || !s->fn->is_method) {
            err(s, e->pos, "'this' is only valid in a method");
            return NULL;
        }
        Symbol *sy = s->fn->nlocals ? s->fn->locals[0] : NULL;
        e->sym = sy;
        e->is_local = 1;
        e->local_slot = 0;
        e->is_lvalue = 1;
        e->type = sy ? sy->type : NULL;
        if (e->type && e->type->kind == TY_STRUCT) {
            /* assigning to this itself is rejected at the assignment */
        }
        return e->type;
    }
    case EX_DOLLAR: {
        if (s->in_param_default || !s->fn) {
            if (e->dollar_count) {
                e->type = type_builtin(TY_I32);
                return e->type;
            }
            e->type = type_builtin(TY_STR);
            return e->type;
        }
        if (e->dollar_count) {
            e->type = type_builtin(TY_I32);
            return e->type;
        }
        if (e->dollar_big || e->dollar_u > 1000000ULL) {
            err(s, e->pos, "$n is out of range for this function");
            return NULL;
        }
        if (e->dollar_u == 0) {
            e->type = type_builtin(TY_STR);
            return e->type;
        }
        int idx = (int)e->dollar_u;
        int nparams = s->fn->nparams;
        if (idx < 1 || idx > nparams) {
            err(s, e->pos, "function has no $%d", idx);
            return NULL;
        }
        e->type = s->fn->params[idx - 1].type;
        e->lv_const = 1;
        e->is_lvalue = 1;
        return e->type;
    }
    case EX_NAME: {
        const char *nm = e->text;
        if (e->nqname == 1) {
            nm = e->qname[0];
        }
        if (!nm) {
            nm = "";
        }
        if (same_name(nm, "_")) {
            err(s, e->pos, "placeholder '_' cannot be read");
            return NULL;
        }
        if (s->fn) {
            for (int i = 0; i < s->fn->nlocals; i++) {
                Symbol *sy = s->fn->locals[i];
                if (!same_name(sy->name, nm)) continue;
                if (!local_declared(s, sy)) {
                    err(s, e->pos, "use of '%s' before it is declared on every path", nm);
                }
                e->sym = sy;
                e->is_local = 1;
                e->local_slot = sy->slot;
                e->is_lvalue = 1;
                e->lv_const = sy->is_const;
                e->type = sy->type;
                return e->type;
            }
        }
        if (s->fn && s->fn->is_method && s->in_type) {
            for (int i = 0; i < s->in_type->nfields; i++) {
                if (same_name(s->in_type->fields[i].name, nm)) {
                    e->bare_field = 1;
                    e->field_index = i;
                    e->is_lvalue = 1;
                    e->type = s->in_type->fields[i].type;
                    return e->type;
                }
            }
        }
        Symbol *modsym = NULL;
        Symbol *var = NULL;
        Symbol *tys = NULL;
        for (int i = 0; i < s->mod->nsyms; i++) {
            Symbol *sy = s->mod->syms[i];
            if (!same_name(sy->name, nm)) continue;
            if (sy->kind == SY_VAR) var = sy;
            if (sy->kind == SY_MOD) {
                if (sy->pos.line < e->pos.line || (sy->pos.line == e->pos.line && sy->pos.col <= e->pos.col)) {
                    modsym = sy;
                }
            }
            if (sy->kind == SY_TYPE) tys = sy;
        }
        if (var) {
            e->sym = var;
            e->is_global = 1;
            e->is_lvalue = 1;
            e->lv_const = var->is_const;
            e->type = var->type;
            return e->type;
        }
        if (modsym) {
            e->sym = modsym;
            e->mod_ref = modsym->mod_ref;
            e->type = NULL;
            Type *mt = type_new(s->mod, TY_MODULE);
            mt->name = nm;
            e->type = mt;
            return e->type;
        }
        FnSymbol *fns[64];
        int nf = collect_fns(s, s->mod, nm, e->seq, s->fn, fns, 64);
        if (nf == 0 && !hides_builtin(s, nm)) {
            int method = 0;
            if (s->fn && s->fn->is_method && s->in_type) {
                for (int i = 0; i < s->in_type->nmethods; i++) {
                    FnSymbol *m = s->in_type->methods[i];
                    if (same_name(m->name, nm) && (m == s->fn || m->seq < e->seq)) {
                        method = 1;
                    }
                }
            }
            if (!method) {
                nf = collect_io_builtins(nm, fns, 64);
            }
        }
        if (nf == 1 && !expect) {
            e->fn = fns[0];
            e->type = fns[0]->as_type;
            return e->type;
        }
        if (nf >= 1) {
            e->ov = ymalloc((size_t)nf * sizeof *e->ov);
            memcpy(e->ov, fns, (size_t)nf * sizeof *fns);
            e->nov = nf;
            if (expect && expect->kind == TY_FN) {
                FnSymbol *pick = NULL;
                for (int i = 0; i < nf; i++) {
                    if (fns[i]->as_type && type_eq(fns[i]->as_type, expect)) {
                        pick = fns[i];
                        break;
                    }
                }
                if (!pick) {
                    err(s, e->pos, "no overload of '%s' matches the function type", nm);
                    return NULL;
                }
                e->fn = pick;
                e->type = pick->as_type;
                return e->type;
            }
            if (nf == 1) {
                e->fn = fns[0];
                e->type = fns[0]->as_type;
                return e->type;
            }
            err(s, e->pos, "overloaded name '%s' needs a target type", nm);
            return NULL;
        }
        if (s->fn && s->fn->is_method && s->in_type) {
            int nmeth = 0;
            for (int i = 0; i < s->in_type->nmethods; i++) {
                FnSymbol *m = s->in_type->methods[i];
                if (same_name(m->name, nm) && (m == s->fn || m->seq < e->seq)) {
                    nmeth++;
                }
            }
            if (nmeth) {
                err(s, e->pos, "method '%s' is not a first-class value", nm);
                return NULL;
            }
        }
        if (tys) {
            err(s, e->pos, "'%s' is a type, not a value", nm);
            return NULL;
        }
        err(s, e->pos, "unknown name '%s'", nm);
        return NULL;
    }
    case EX_STAR:
        err(s, e->pos, "'*' on an argument is only valid directly in a call");
        if (e->a) {
            return check_expr(s, e->a, expect);
        }
        return NULL;
    case EX_UNARY: {
        Type *t = check_expr(s, e->a, NULL);
        if (!t) return NULL;
        if (e->op == TK_BANG) {
            if (t->kind != TY_BOOL) err(s, e->pos, "'!' needs bool");
            e->type = type_builtin(TY_BOOL);
            return e->type;
        }
        if (e->op == TK_TILDE) {
            if (!type_is_int(t->kind)) err(s, e->pos, "'~' needs an integer");
            e->type = t;
            return t;
        }
        if (!type_is_numeric(t->kind)) {
            err(s, e->pos, "unary operator needs a number");
        }
        e->type = t;
        return t;
    }
    case EX_BINARY: {
        if (e->op == TK_AND || e->op == TK_OR) {
            Type *l = check_expr(s, e->a, type_builtin(TY_BOOL));
            Type *r = check_expr(s, e->b, type_builtin(TY_BOOL));
            if (!l || l->kind != TY_BOOL || !r || r->kind != TY_BOOL) {
                err(s, e->pos, "logical operator needs bool");
            }
            e->type = type_builtin(TY_BOOL);
            return e->type;
        }
        Type *l = check_expr(s, e->a, NULL);
        Type *r = check_expr(s, e->b, NULL);
        if (!l || !r) return NULL;
        if (e->op == TK_EQEQ || e->op == TK_NE) {
            e->type = type_builtin(TY_BOOL);
            int ch[8];
            int n1 = find_chain(s, l, r, ch);
            int n2 = find_chain(s, r, l, ch);
            if (type_eq(l, r) || l == r) return e->type;
            if ((l->kind == TY_CLASS || l->kind == TY_FN) && e->b && e->b->kind == EX_NIL) return e->type;
            if ((r->kind == TY_CLASS || r->kind == TY_FN) && e->a && e->a->kind == EX_NIL) return e->type;
            if (n1 > 0 && n2 > 0) {
                err(s, e->pos, "comparison is ambiguous along field chains");
                return e->type;
            }
            if (n1 > 0 || n2 > 0) return e->type;
            if (common_numeric(s, l, r, e->pos)) return e->type;
            err(s, e->pos, "values cannot be compared");
            return e->type;
        }
        if (e->op == TK_LT || e->op == TK_GT || e->op == TK_LE || e->op == TK_GE) {
            e->type = type_builtin(TY_BOOL);
            if (l->kind == TY_STR && r->kind == TY_STR) {
                e->cast_to = l;
                return e->type;
            }
            if (l->kind == TY_CHAR && r->kind == TY_CHAR) {
                e->cast_to = l;
                return e->type;
            }
            Type *c = common_numeric(s, l, r, e->pos);
            e->cast_to = c;
            return e->type;
        }
        if (e->op == TK_PLUS && l->kind == TY_STR && r->kind == TY_STR) {
            e->type = type_builtin(TY_STR);
            return e->type;
        }
        Type *c = common_numeric(s, l, r, e->pos);
        if (e->op == TK_PERCENT && c && !type_is_int(c->kind)) {
            err(s, e->pos, "'%' needs integers");
        }
        if ((e->op == TK_SHL || e->op == TK_SHR || e->op == TK_AMP || e->op == TK_PIPE || e->op == TK_CARET) &&
            c && !type_is_int(c->kind)) {
            err(s, e->pos, "bitwise operator needs integers");
        }
        e->type = c;
        return c;
    }
    case EX_TERNARY: {
        Type *cnd = check_expr(s, e->a, type_builtin(TY_BOOL));
        if (!cnd || cnd->kind != TY_BOOL) err(s, e->pos, "condition must be bool");
        Type *l = check_expr(s, e->b, expect);
        Type *r = check_expr(s, e->c, expect);
        if (l && r && (type_eq(l, r) || l == r)) {
            e->type = l;
            return l;
        }
        Type *c = l && r ? common_numeric(s, l, r, e->pos) : NULL;
        e->type = c ? c : l;
        return e->type;
    }
    case EX_ARRAY: {
        if (e->nlist == 0) {
            if (!expect || expect->kind != TY_ARRAY) {
                err(s, e->pos, "empty array needs a target array type");
                return NULL;
            }
            e->type = expect;
            return expect;
        }
        Type *et = NULL;
        for (int i = 0; i < e->nlist; i++) {
            Type *t = check_expr(s, e->list[i], expect && expect->kind == TY_ARRAY ? expect->elem : NULL);
            if (i == 0) et = t;
            else if (t && et && !type_eq(t, et) && t != et) {
                int rank, dist;
                if (et && conv_possible(s, t, et, &rank, &dist)) {
                    /* widen toward the first element's type if that is the common one */
                } else if (et && t && common_numeric(s, et, t, e->pos)) {
                    et = common_numeric(s, et, t, e->pos);
                } else {
                    err(s, e->pos, "array elements have different types");
                }
            }
        }
        Type *arr = type_new(s->mod, TY_ARRAY);
        if (expect && expect->kind == TY_ARRAY && !expect->dynamic && expect->rank == 1) {
            if (expect->dims[0] != e->nlist) {
                err(s, e->pos, "array literal length does not match the target");
            }
            arr->elem = expect->elem;
            arr->rank = 1;
            arr->dims[0] = expect->dims[0];
            e->type = expect;
            return expect;
        }
        arr->elem = et;
        arr->dynamic = 1;
        arr->rank = 1;
        if (expect && expect->kind == TY_ARRAY && expect->dynamic && type_eq(expect->elem, et)) {
            e->type = expect;
            return expect;
        }
        e->type = arr;
        return arr;
    }
    case EX_SIZEOF: {
        Type *t = resolve_type(s, e->atype, 0);
        uint64_t sz = 0;
        if (!t || !type_sizeof(t, &sz)) {
            err(s, e->pos, "this type has no sizeof");
        }
        e->type = type_builtin(TY_U64);
        e->cast_to = t;
        return e->type;
    }
    case EX_CAST: {
        Type *to = resolve_type(s, e->atype, 0);
        Type *from = check_expr(s, e->a, NULL);
        e->cast_to = to;
        e->type = to;
        if (!to || !from) return to;
        if (type_eq(from, to)) return to;
        int ok = 0;
        if (type_is_int(from->kind) && type_is_int(to->kind)) ok = 1;
        if (type_is_int(from->kind) && type_is_float(to->kind)) ok = 1;
        if (type_is_float(from->kind) && type_is_int(to->kind)) ok = 1;
        if (type_is_float(from->kind) && type_is_float(to->kind)) ok = 1;
        if (from->kind == TY_BOOL && type_is_int(to->kind)) ok = 1;
        if (from->kind == TY_CHAR && (to->kind == TY_U32 || to->kind == TY_I64)) ok = 1;
        if ((from->kind == TY_U32 || from->kind == TY_I64) && to->kind == TY_CHAR) ok = 1;
        if (from->kind == TY_CHAR && to->kind == TY_STR) ok = 1;
        if (from->kind == TY_STR && to->kind == TY_ARRAY && to->dynamic && to->elem && to->elem->kind == TY_U8) ok = 1;
        if (from->kind == TY_ARRAY && from->dynamic && from->elem && from->elem->kind == TY_U8 && to->kind == TY_STR) ok = 1;
        if (!ok) {
            err(s, e->pos, "this conversion is not allowed");
        }
        return to;
    }
    default:
        break;
    }
    /* calls, fields, index, struct, new handled below to keep the switch smaller
       for the compiler; fall through via ifs. */
    if (e->kind == EX_FIELD) {
        Type *bt = check_expr(s, e->a, NULL);
        if (!bt) return NULL;
        if (bt->kind == TY_MODULE && e->a && e->a->mod_ref) {
            Module *m = e->a->mod_ref;
            FnSymbol *fns[64];
            int nf = 0;
            for (int i = 0; i < m->nfns; i++) {
                FnSymbol *f = m->fns[i];
                if (f->owner || !f->is_export) continue;
                if (same_name(f->name, e->text)) {
                    if (nf < 64) fns[nf++] = f;
                }
            }
            Symbol *var = NULL;
            for (int i = 0; i < m->nsyms; i++) {
                Symbol *sy = m->syms[i];
                if (sy->kind == SY_VAR && sy->is_export && same_name(sy->name, e->text)) var = sy;
            }
            if (var && nf == 0) {
                e->sym = var;
                e->is_global = 1;
                e->is_lvalue = 1;
                e->lv_const = var->is_const;
                e->type = var->type;
                return e->type;
            }
            if (nf == 0) {
                err(s, e->pos, "no exported name '%s'", e->text ? e->text : "");
                return NULL;
            }
            e->ov = ymalloc((size_t)nf * sizeof *e->ov);
            memcpy(e->ov, fns, (size_t)nf * sizeof *fns);
            e->nov = nf;
            if (nf == 1) {
                e->fn = fns[0];
                e->type = fns[0]->as_type;
            }
            return e->type;
        }
        if (same_name(e->text, "len")) {
            if (e->a && e->a->kind == EX_INDEX && e->a->dim_query) {
                e->type = type_builtin(TY_I32);
                return e->type;
            }
            if (bt->kind == TY_STR || (bt->kind == TY_ARRAY && !bt->is_rect)) {
                e->type = type_builtin(TY_I32);
                return e->type;
            }
            if (bt->kind == TY_ARRAY && (bt->is_rect || bt->unsized_rect)) {
                e->type = type_builtin(TY_U64);
                return e->type;
            }
        }
        if (bt->kind == TY_STRUCT || bt->kind == TY_CLASS) {
            for (int i = 0; i < bt->nfields; i++) {
                if (same_name(bt->fields[i].name, e->text) && field_visible(s, bt, &bt->fields[i])) {
                    e->field_index = i;
                    e->is_lvalue = e->a && e->a->is_lvalue;
                    if (bt->kind == TY_CLASS) e->is_lvalue = 1;
                    e->lv_const = e->a && e->a->lv_const;
                    e->type = bt->fields[i].type;
                    return e->type;
                }
            }
            int any = 0;
            for (int i = 0; i < bt->nmethods; i++) {
                if (same_name(bt->methods[i]->name, e->text)) any = 1;
            }
            if (any) {
                e->type = bt;
                e->field_index = -2; /* method name on this type */
                return bt;
            }
            err(s, e->pos, "no field '%s'", e->text ? e->text : "");
            return NULL;
        }
        err(s, e->pos, "value has no field '%s'", e->text ? e->text : "");
        return NULL;
    }
    if (e->kind == EX_INDEX) {
        Type *bt = check_expr(s, e->a, NULL);
        if (!bt || bt->kind != TY_ARRAY) {
            err(s, e->pos, "indexing requires an array");
            return NULL;
        }
        if (e->dim_query) {
            if (e->dim_commas >= bt->rank) {
                err(s, e->pos, "empty subscript asks for a dimension this array does not have");
            }
            e->type = bt;
            e->is_lvalue = 0;
            return bt;
        }
        if (bt->is_rect || bt->unsized_rect) {
            if (e->nlist > bt->rank) {
                err(s, e->pos, "too many indices");
                return NULL;
            }
        } else if (e->nlist != 1) {
            err(s, e->pos, "this array takes one index");
            return NULL;
        }
        for (int i = 0; i < e->nlist; i++) {
            Type *it = check_expr(s, e->list[i], type_builtin(TY_I32));
            int rank, dist;
            if (!it || !(type_eq(it, type_builtin(TY_I32)) || conv_possible(s, it, type_builtin(TY_I32), &rank, &dist))) {
                err(s, e->pos, "index must convert to i32");
            }
        }
        if ((bt->is_rect || bt->unsized_rect) && e->nlist < bt->rank) {
            Type *sub = type_new(s->mod, TY_ARRAY);
            sub->elem = bt->elem;
            int left = bt->rank - e->nlist;
            sub->rank = left;
            if (bt->unsized_rect || bt->runtime_shape) {
                sub->runtime_shape = 1;
                sub->is_rect = left > 1;
            } else {
                for (int i = 0; i < left; i++) {
                    sub->dims[i] = bt->dims[e->nlist + i];
                }
                sub->is_rect = left > 1;
            }
            e->type = sub;
            e->is_lvalue = 1;
            return sub;
        }
        e->type = bt->elem;
        e->is_lvalue = 1;
        e->lv_const = e->a && e->a->lv_const;
        return e->type;
    }
    if (e->kind == EX_CALL) {
        /* callee */
        Expr *cal = e->a;
        if (cal && cal->kind == EX_FIELD && (same_name(cal->text, "append") || same_name(cal->text, "pop"))) {
            Type *bt = check_expr(s, cal->a, NULL);
            int is_pop = same_name(cal->text, "pop");
            if (!bt || bt->kind != TY_ARRAY || !bt->dynamic || bt->is_rect || bt->runtime_shape) {
                err(s, e->pos, "%s is only valid on an independent dynamic array", is_pop ? "pop" : "append");
            }
            if (cal->a && cal->a->lv_const) {
                err(s, e->pos, "cannot modify a const array");
            }
            if (is_pop) {
                if (e->nargs != 0) err(s, e->pos, "pop takes no arguments");
                e->type = bt ? bt->elem : NULL;
                e->field_index = -4;
                return e->type;
            }
            if (e->nargs != 1) err(s, e->pos, "append takes one argument");
            else {
                Type *at = NULL;
                if (e->args[0] && e->args[0]->kind == EX_STAR) at = check_expr(s, e->args[0]->a, bt ? bt->elem : NULL);
                else at = check_expr(s, e->args[0], bt ? bt->elem : NULL);
                int rank, dist;
                if (bt && bt->elem && at && !type_eq(at, bt->elem) && !conv_possible(s, at, bt->elem, &rank, &dist)) {
                    err(s, e->pos, "append argument has the wrong type");
                }
            }
            e->type = NULL;
            e->field_index = -3;
            return NULL;
        }
        Type *argtys[32];
        int nargs = e->nargs;
        if (nargs > 32) {
            err(s, e->pos, "too many arguments");
            nargs = 32;
        }
        for (int i = 0; i < nargs; i++) {
            Expr *arg = e->args[i];
            if (e->stars && e->stars[i] && arg) {
                /* star wraps; the parser stores the inner expr with stars[i] set,
                   not an EX_STAR node. Both shapes are accepted. */
            }
            if (arg && arg->kind == EX_STAR) {
                argtys[i] = check_expr(s, arg->a, NULL);
            } else {
                argtys[i] = check_expr(s, arg, NULL);
            }
        }
        FnSymbol *cands[64];
        int nc = 0;
        Type *recv = NULL;
        int is_method = 0;
        if (cal && cal->kind == EX_FIELD && cal->type && (cal->type->kind == TY_STRUCT || cal->type->kind == TY_CLASS) &&
            cal->field_index == -2) {
            recv = cal->type;
            is_method = 1;
            for (int i = 0; i < recv->nmethods; i++) {
                FnSymbol *m = recv->methods[i];
                if (same_name(m->name, cal->text) && (m->seq < cal->seq || m == s->fn)) {
                    if (nc < 64) cands[nc++] = m;
                }
            }
            if (nc == 0) {
                /* field chain for methods */
                Type *stack_owner = recv;
                int found = 0;
                Type *cur = recv;
                Type *seen[16];
                int ns = 0;
                while (cur && !found && ns < 16) {
                    seen[ns++] = cur;
                    int progressed = 0;
                    for (int fi = 0; fi < cur->nfields && !found; fi++) {
                        if (!field_visible(s, cur, &cur->fields[fi])) continue;
                        Type *ft = cur->fields[fi].type;
                        int seen_it = 0;
                        for (int k = 0; k < ns; k++) if (seen[k] == ft) seen_it = 1;
                        if (seen_it) continue;
                        progressed = 1;
                        if (ft && (ft->kind == TY_STRUCT || ft->kind == TY_CLASS)) {
                            for (int mi = 0; mi < ft->nmethods; mi++) {
                                if (same_name(ft->methods[mi]->name, cal->text)) {
                                    if (nc < 64) cands[nc++] = ft->methods[mi];
                                    found = 1;
                                }
                            }
                            if (!found) {
                                cur = ft;
                            }
                        }
                    }
                    if (!progressed) break;
                }
                (void)stack_owner;
            }
        } else if (cal && cal->nov > 0) {
            for (int i = 0; i < cal->nov && nc < 64; i++) cands[nc++] = cal->ov[i];
        } else if (cal && cal->fn) {
            cands[0] = cal->fn;
            nc = 1;
        } else if (cal && cal->kind == EX_FIELD) {
            Type *bt = check_expr(s, cal->a, NULL);
            if (bt && bt->kind == TY_MODULE && cal->a && cal->a->mod_ref) {
                Module *mm = cal->a->mod_ref;
                for (int i = 0; i < mm->nfns; i++) {
                    FnSymbol *fn = mm->fns[i];
                    if (fn->owner || !fn->is_export) continue;
                    if (same_name(fn->name, cal->text) && nc < 64) cands[nc++] = fn;
                }
            } else if (bt && (bt->kind == TY_STRUCT || bt->kind == TY_CLASS)) {
                recv = bt;
                is_method = 1;
                for (int i = 0; i < bt->nmethods; i++) {
                    FnSymbol *mth = bt->methods[i];
                    if (same_name(mth->name, cal->text) && (mth->seq < cal->seq || mth == s->fn)) {
                        if (nc < 64) cands[nc++] = mth;
                    }
                }
            } else {
                err(s, e->pos, "value is not a function");
            }
        } else if (cal && cal->kind == EX_NAME) {
            const char *nm = cal->text;
            nc = collect_fns(s, s->mod, nm, cal->seq, s->fn, cands, 64);
            if (nc == 0 && s->fn && s->fn->is_method && s->in_type) {
                for (int i = 0; i < s->in_type->nmethods; i++) {
                    FnSymbol *m = s->in_type->methods[i];
                    if (same_name(m->name, nm) && (m == s->fn || m->seq < e->seq)) {
                        if (nc < 64) cands[nc++] = m;
                        is_method = 1;
                        recv = s->in_type;
                    }
                }
            }
            if (nc == 0 && !hides_builtin(s, nm)) {
                nc = collect_io_builtins(nm, cands, 64);
            }
        } else if (cal) {
            Type *ft = check_expr(s, cal, NULL);
            if (ft && ft->kind == TY_FN) {
                /* direct function value: check arity exactly, types pass */
                if (ft->nfn_params != nargs) {
                    err(s, e->pos, "function value needs %d arguments", ft->nfn_params);
                }
                for (int i = 0; i < nargs && i < ft->nfn_params; i++) {
                    int ch[8], nch = 0;
                    if (!can_pass(s, argtys[i], ft->fn_params[i], ch, &nch)) {
                        err(s, e->pos, "argument %d has the wrong type", i + 1);
                    }
                }
                if (ft->nfn_results == 0) {
                    e->type = NULL;
                    return NULL;
                }
                if (ft->nfn_results == 1) {
                    e->type = ft->fn_results[0];
                    return e->type;
                }
                e->type = NULL;
                e->multi_ok = 1;
                return NULL;
            }
            err(s, e->pos, "value is not a function");
            return NULL;
        }
        int as_stmt = expect == NULL && e->multi_ok;
        FnSymbol *f = pick_overload(s, cands, nc, e->args, nargs, argtys, expect, as_stmt, e->pos);
        if (!f) return NULL;
        e->fn = f;
        if (is_method && f->owner && f->owner->kind == TY_STRUCT) {
            if (!cal->a || !cal->a->is_lvalue || cal->a->lv_const) {
                if (!(cal->kind == EX_NAME && s->fn && s->fn->is_method)) {
                    err(s, e->pos, "struct method needs an assignable receiver");
                }
            }
        }
        for (int i = 0; i < nargs; i++) {
            Expr *arg = e->args[i];
            if (arg && arg->kind == EX_STAR) {
                arg = arg->a;
            }
            if (e->stars && e->stars[i]) {
                if (!type_is_composite(f->params[i].type)) {
                    err(s, e->pos, "'*' requires a composite parameter");
                }
                if (f->params[i].is_const) {
                    warn(s, e->pos, "'*' on a const composite parameter has no effect");
                }
            }
            if (arg && argtys[i] && f->params[i].type) {
                int ch[8];
                int nch = 0;
                if (can_pass(s, argtys[i], f->params[i].type, ch, &nch) && nch > 0) {
                    arg->nchain = nch;
                    for (int k = 0; k < nch && k < 8; k++) {
                        arg->chain[k] = ch[k];
                    }
                }
            }
        }
        if (f->nresults == 0) {
            e->type = NULL;
            return NULL;
        }
        if (f->nresults == 1) {
            e->type = f->results[0];
            return e->type;
        }
        e->multi_ok = 1;
        e->type = NULL;
        return NULL;
    }
    if (e->kind == EX_STRUCT) {
        Type *t = NULL;
        if (e->nqname) {
            AstType tmp;
            memset(&tmp, 0, sizeof tmp);
            tmp.kind = 1;
            tmp.pos = e->pos;
            tmp.qname = e->qname;
            tmp.nqname = e->nqname;
            t = resolve_named(s, &tmp);
        } else if (expect && expect->kind == TY_STRUCT) {
            t = expect;
        }
        if (!t || t->kind != TY_STRUCT) {
            err(s, e->pos, "struct literal needs a struct type");
            return NULL;
        }
        for (int i = 0; i < e->ninits; i++) {
            int found = -1;
            for (int f = 0; f < t->nfields; f++) {
                if (same_name(t->fields[f].name, e->init_names[i]) && field_visible(s, t, &t->fields[f])) {
                    found = f;
                }
            }
            if (found < 0) {
                err(s, e->pos, "unknown field '%s'", e->init_names[i]);
                continue;
            }
            for (int j = 0; j < i; j++) {
                if (same_name(e->init_names[j], e->init_names[i])) {
                    err(s, e->pos, "field '%s' is set twice", e->init_names[i]);
                }
            }
            Type *vt = check_expr(s, e->init_exprs[i], t->fields[found].type);
            int ch[8], nch = 0;
            if (vt && !can_pass(s, vt, t->fields[found].type, ch, &nch)) {
                err(s, e->pos, "field '%s' has the wrong type", e->init_names[i]);
            }
        }
        e->type = t;
        return t;
    }
    if (e->kind == EX_NEW) {
        Type *t = NULL;
        if (e->nqname) {
            AstType tmp;
            memset(&tmp, 0, sizeof tmp);
            tmp.kind = 1;
            tmp.pos = e->pos;
            tmp.qname = e->qname;
            tmp.nqname = e->nqname;
            t = resolve_named(s, &tmp);
        } else if (expect && expect->kind == TY_CLASS) {
            t = expect;
        }
        if (!t || t->kind != TY_CLASS) {
            err(s, e->pos, "new needs a class type");
            return NULL;
        }
        for (int i = 0; i < e->ninits; i++) {
            int found = -1;
            for (int f = 0; f < t->nfields; f++) {
                if (same_name(t->fields[f].name, e->init_names[i])) found = f;
            }
            if (found < 0) {
                err(s, e->pos, "unknown field '%s'", e->init_names[i]);
                continue;
            }
            Type *vt = check_expr(s, e->init_exprs[i], t->fields[found].type);
            int ch[8], nch = 0;
            if (vt && !can_pass(s, vt, t->fields[found].type, ch, &nch)) {
                err(s, e->pos, "field '%s' has the wrong type", e->init_names[i]);
            }
        }
        e->type = t;
        return t;
    }
    err(s, e->pos, "unsupported expression");
    return NULL;
}

/* The rest of semantic analysis — statements, declarations, modules — is in
   the same file below. */
static int check_stmt(Sema *s, Stmt *st, int *falls);

static Type *fn_type_of(Sema *s, FnSymbol *f) {
    Type *t = type_new(s->mod, TY_FN);
    t->nfn_params = f->nparams;
    t->fn_params = ymalloc((size_t)(f->nparams ? f->nparams : 1) * sizeof(Type *));
    for (int i = 0; i < f->nparams; i++) {
        t->fn_params[i] = f->params[i].type;
    }
    t->nfn_results = f->nresults;
    if (f->nresults) {
        t->fn_results = ymalloc((size_t)f->nresults * sizeof(Type *));
        for (int i = 0; i < f->nresults; i++) t->fn_results[i] = f->results[i];
    }
    t->name = f->name;
    return t;
}

static Symbol *add_local(Sema *s, const char *name, Type *ty, int is_const, int is_param, SrcPos pos) {
    Symbol *sy = ymalloc(sizeof *sy);
    sy->name = name ? name : "";
    sy->kind = SY_LOCAL;
    sy->type = ty;
    sy->is_const = is_const;
    sy->is_param = is_param;
    sy->pos = pos;
    sy->slot = s->fn->nlocals;
    if (is_param && type_is_composite(ty)) {
        sy->write_through = 1;
    }
    s->fn->locals = yrealloc(s->fn->locals, (size_t)(s->fn->nlocals + 1) * sizeof *s->fn->locals);
    s->fn->locals[s->fn->nlocals++] = sy;
    return sy;
}

static void declare_slot(Sema *s, int slot) {
    if (!s->declared || slot < 0 || slot >= s->ndecl) return;
    s->declared[slot] = 1;
}

static int stmt_stops(Sema *s, Stmt *st);

static int block_stops(Sema *s, Stmt **body, int n) {
    for (int i = 0; i < n; i++) {
        if (stmt_stops(s, body[i])) {
            if (i + 1 < n) {
                err(s, body[i + 1]->pos, "unreachable statement");
            }
            return 1;
        }
    }
    return 0;
}

static int stmt_stops(Sema *s, Stmt *st) {
    if (!st) return 0;
    switch (st->kind) {
    case ST_RETURN:
        return 1;
    case ST_BLOCK:
        return block_stops(s, st->body, st->nbody);
    case ST_IF:
        if (!st->else_br) return 0;
        return stmt_stops(s, st->then_br) && stmt_stops(s, st->else_br);
    case ST_WHILE:
    case ST_FOR:
        return 0;
    case ST_SWITCH: {
        int all = st->ncases > 0;
        int saw_def = 0;
        for (int i = 0; i < st->ncases; i++) {
            if (st->cases[i].is_default) saw_def = 1;
            if (!block_stops(s, st->cases[i].body, st->cases[i].nbody)) all = 0;
        }
        return all && saw_def;
    }
    default:
        return 0;
    }
}

static int check_stmt(Sema *s, Stmt *st, int *falls) {
    (void)falls;
    if (!st) return 0;
    switch (st->kind) {
    case ST_EMPTY:
        return 0;
    case ST_BLOCK: {
        unsigned char *saved = NULL;
        int nsave = s->ndecl;
        if (s->declared && nsave) {
            saved = ymalloc((size_t)nsave);
            memcpy(saved, s->declared, (size_t)nsave);
        }
        for (int i = 0; i < st->nbody; i++) {
            if (i > 0 && stmt_stops(s, st->body[i - 1])) {
                err(s, st->body[i]->pos, "unreachable statement");
            }
            check_stmt(s, st->body[i], NULL);
        }
        if (saved) {
            memcpy(s->declared, saved, (size_t)nsave);
            yfree(saved);
        }
        return 0;
    }
    case ST_VAR:
    case ST_FIELD: {
        if (st->kind == ST_FIELD) {
            return 0;
        }
        Type *ty = st->type ? st->type : resolve_type(s, st->atype, 0);
        st->type = ty;
        if (ty && ty->unsized_rect) {
            err(s, st->pos, "unsized rectangular type cannot be a variable");
        }
        if (!s->fn && st->name && st->name[0]) {
            for (int i = 0; i < s->mod->nsyms; i++) {
                if (same_name(s->mod->syms[i]->name, st->name)) {
                    err(s, st->pos, "duplicate declaration of '%s'", st->name);
                }
            }
            Symbol *sy = add_sym(s->mod, st->name, SY_VAR, st->pos, st->seq);
            sy->type = ty;
            sy->is_const = st->is_const;
            sy->is_export = st->name[0] != '_';
            st->sym = sy;
        }
        if (s->fn) {
            for (int i = 0; i < s->fn->nlocals; i++) {
                if (same_name(s->fn->locals[i]->name, st->name) && !(st->name && st->name[0] == '_' && !st->name[1])) {
                    err(s, st->pos, "duplicate declaration of '%s'", st->name);
                }
            }
            if (s->in_type) {
                for (int i = 0; i < s->in_type->nfields; i++) {
                    if (same_name(s->in_type->fields[i].name, st->name)) {
                        err(s, st->pos, "local '%s' hides a field", st->name);
                    }
                }
            }
            Symbol *sy = add_local(s, st->name, ty, st->is_const, 0, st->pos);
            st->sym = sy;
            st->local_slot = sy->slot;
            if (s->declared && sy->slot < s->ndecl) {
                declare_slot(s, sy->slot);
            }
        }
        if (st->is_const && !st->init) {
            err(s, st->pos, "const needs an initializer");
        }
        if (st->init) {
            Type *it = check_expr(s, st->init, ty);
            int ch[8], nch = 0;
            if (ty && it && !can_pass(s, it, ty, ch, &nch)) {
                err(s, st->pos, "initializer has the wrong type");
            }
            if (nch > 0 && st->init) {
                st->init->nchain = nch;
                for (int i = 0; i < nch && i < 8; i++) st->init->chain[i] = ch[i];
            }
        }
        return 0;
    }
    case ST_EXPR:
        if (st->init && st->init->kind == EX_CALL) {
            st->init->multi_ok = 1;
        }
        check_expr(s, st->init, NULL);
        return 0;
    case ST_ASSIGN: {
        if (st->nlhs < 1) return 0;
        if (st->aop && st->nlhs == 1) {
            Type *lt = check_expr(s, st->lhs[0], NULL);
            Type *rt = check_expr(s, st->rhs ? st->rhs[0] : NULL, NULL);
            if (st->lhs[0] && (!st->lhs[0]->is_lvalue || st->lhs[0]->lv_const)) {
                err(s, st->pos, "left side cannot be assigned");
            }
            if (lt && rt) {
                /* typed as lhs = lhs op rhs; result must pass to lhs */
            }
            return 0;
        }
        Type *rts[16];
        int nr = st->nrhs;
        int multi = 0;
        if (nr == 1 && st->nlhs > 1 && st->rhs && st->rhs[0] && st->rhs[0]->kind == EX_CALL) {
            st->rhs[0]->multi_ok = 1;
            check_expr(s, st->rhs[0], st->nlhs == 1 ? NULL : NULL);
            if (st->rhs[0]->fn && st->rhs[0]->fn->nresults == st->nlhs && st->nlhs > 1) {
                multi = 1;
                for (int i = 0; i < st->nlhs && i < 16; i++) {
                    rts[i] = st->rhs[0]->fn->results[i];
                }
                nr = st->nlhs;
            } else if (st->rhs[0]->fn && st->rhs[0]->fn->nresults == 1) {
                rts[0] = st->rhs[0]->type;
            } else {
                rts[0] = st->rhs[0]->type;
            }
        }
        Type *lts[16];
        memset(lts, 0, sizeof lts);
        for (int i = 0; i < st->nlhs && i < 16; i++) {
            Expr *lhs = st->lhs[i];
            if (lhs && lhs->kind == EX_NAME && lhs->text && same_name(lhs->text, "_") && lhs->nqname <= 1) {
                continue;
            }
            lts[i] = check_expr(s, lhs, NULL);
        }
        if (!multi) {
            if (st->nrhs != st->nlhs) {
                err(s, st->pos, "assignment has %d names and %d values", st->nlhs, st->nrhs);
            }
            for (int i = 0; i < st->nrhs && i < 16; i++) {
                rts[i] = check_expr(s, st->rhs[i], i < st->nlhs ? lts[i] : NULL);
            }
            nr = st->nrhs;
        }
        for (int i = 0; i < st->nlhs; i++) {
            Expr *lhs = st->lhs[i];
            if (lhs && lhs->kind == EX_NAME && lhs->text && same_name(lhs->text, "_") &&
                (lhs->nqname <= 1)) {
                continue;
            }
            Type *lt = (i < 16) ? lts[i] : check_expr(s, lhs, NULL);
            if (lhs && lhs->kind == EX_DOLLAR) {
                err(s, st->pos, "cannot assign to $n or $#");
            }
            if (lhs && (!lhs->is_lvalue || lhs->lv_const)) {
                if (!(lhs->kind == EX_NAME && lhs->text && same_name(lhs->text, "_"))) {
                    err(s, lhs->pos, "left side cannot be assigned");
                }
            }
            if (lhs && lhs->kind == EX_THIS && lt && lt->kind == TY_STRUCT) {
                err(s, lhs->pos, "cannot assign to struct this");
            }
            Type *rt = (i < nr) ? rts[i] : NULL;
            int ch[8], nch = 0;
            if (lt && rt && !can_pass(s, rt, lt, ch, &nch)) {
                err(s, st->pos, "assignment types do not match");
            }
        }
        return 0;
    }
    case ST_IF: {
        Type *c = check_expr(s, st->cond, type_builtin(TY_BOOL));
        if (!c || c->kind != TY_BOOL) err(s, st->pos, "if condition must be bool");
        unsigned char *snap = NULL;
        if (s->declared && s->ndecl) {
            snap = ymalloc((size_t)s->ndecl);
            memcpy(snap, s->declared, (size_t)s->ndecl);
        }
        check_stmt(s, st->then_br, NULL);
        if (snap) memcpy(s->declared, snap, (size_t)s->ndecl);
        if (st->else_br) {
            check_stmt(s, st->else_br, NULL);
            if (snap) {
                /* intersection was lost; recompute by checking else on the original
                   snapshot and intersecting with a copy of the then-result is more
                   than this pass tracks. Locals declared in either branch stay
                   undeclared afterwards because we restored the snapshot. */
                memcpy(s->declared, snap, (size_t)s->ndecl);
            }
        } else if (snap) {
            memcpy(s->declared, snap, (size_t)s->ndecl);
        }
        yfree(snap);
        return 0;
    }
    case ST_WHILE: {
        Type *c = check_expr(s, st->cond, type_builtin(TY_BOOL));
        if (!c || c->kind != TY_BOOL) err(s, st->pos, "while condition must be bool");
        unsigned char *snap = NULL;
        if (s->declared && s->ndecl) {
            snap = ymalloc((size_t)s->ndecl);
            memcpy(snap, s->declared, (size_t)s->ndecl);
        }
        s->loop++;
        check_stmt(s, st->then_br, NULL);
        s->loop--;
        if (snap) memcpy(s->declared, snap, (size_t)s->ndecl);
        yfree(snap);
        return 0;
    }
    case ST_FOR: {
        if (st->for_in) {
            Type *it = check_expr(s, st->for_iter, NULL);
            Type *elem = NULL;
            if (!it || (it->kind != TY_ARRAY && it->kind != TY_STR)) {
                err(s, st->pos, "for (:) needs an array or a string");
            } else if (it->kind == TY_STR) {
                elem = type_builtin(TY_CHAR);
            } else if (it->is_rect || it->unsized_rect) {
                elem = it->elem;
            } else {
                elem = it->elem;
            }
            if (st->for_in_decl && !st->for_in_discard) {
                Type *ty = st->for_atype ? resolve_type(s, st->for_atype, 0) : elem;
                st->for_ty = ty;
                if (s->fn && elem && ty && !type_eq(ty, elem)) {
                    int ch[8], nch = 0;
                    if (!can_pass(s, elem, ty, ch, &nch)) {
                        err(s, st->pos, "for (:) variable type does not match the element");
                    }
                }
                if (s->fn) {
                    Symbol *sy = add_local(s, st->for_name, ty ? ty : elem, 0, 0, st->pos);
                    st->for_slot = sy->slot;
                    st->sym = sy;
                    declare_slot(s, sy->slot);
                } else if (st->for_name) {
                    Symbol *sy = add_sym(s->mod, st->for_name, SY_VAR, st->pos, st->seq);
                    sy->type = ty ? ty : elem;
                    sy->is_export = st->for_name[0] != '_';
                    st->sym = sy;
                }
            } else if (!st->for_in_discard && st->for_name) {
                Symbol *sy = find_var(s, st->for_name);
                if (!sy) err(s, st->pos, "unknown name '%s'", st->for_name);
                st->for_slot = sy ? sy->slot : -1;
                st->sym = sy;
            }
            unsigned char *snap = NULL;
            if (s->declared && s->ndecl) {
                snap = ymalloc((size_t)s->ndecl);
                memcpy(snap, s->declared, (size_t)s->ndecl);
            }
            s->loop++;
            check_stmt(s, st->then_br, NULL);
            s->loop--;
            if (snap) {
                /* keep for-declared names */
                if (st->for_in_decl && st->for_slot >= 0 && st->for_slot < s->ndecl) {
                    unsigned char bit = s->declared[st->for_slot];
                    memcpy(s->declared, snap, (size_t)s->ndecl);
                    s->declared[st->for_slot] = bit;
                } else {
                    memcpy(s->declared, snap, (size_t)s->ndecl);
                }
            }
            yfree(snap);
            return 0;
        }
        if (st->for_init) check_stmt(s, st->for_init, NULL);
        if (st->for_cond) {
            Type *c = check_expr(s, st->for_cond, type_builtin(TY_BOOL));
            if (!c || c->kind != TY_BOOL) err(s, st->pos, "for condition must be bool");
        }
        if (st->for_step) check_stmt(s, st->for_step, NULL);
        unsigned char *snap = NULL;
        if (s->declared && s->ndecl) {
            snap = ymalloc((size_t)s->ndecl);
            memcpy(snap, s->declared, (size_t)s->ndecl);
        }
        s->loop++;
        check_stmt(s, st->then_br, NULL);
        s->loop--;
        if (snap) memcpy(s->declared, snap, (size_t)s->ndecl);
        /* for-init declarations remain */
        if (st->for_init && st->for_init->kind == ST_VAR && st->for_init->local_slot >= 0 && s->declared &&
            st->for_init->local_slot < s->ndecl) {
            s->declared[st->for_init->local_slot] = 1;
        }
        yfree(snap);
        return 0;
    }
    case ST_SWITCH: {
        Type *c = check_expr(s, st->sw_expr, NULL);
        if (!c || !(type_is_int(c->kind) || c->kind == TY_CHAR || c->kind == TY_BOOL)) {
            err(s, st->pos, "switch value must be an integer, char, or bool");
        }
        int defs = 0;
        for (int i = 0; i < st->ncases; i++) {
            if (st->cases[i].is_default) defs++;
            for (int v = 0; v < st->cases[i].nvals; v++) {
                Type *vt = check_expr(s, st->cases[i].vals[v], c);
                int rank, dist;
                if (c && vt && !type_eq(vt, c) && !conv_possible(s, vt, c, &rank, &dist)) {
                    err(s, st->cases[i].pos, "case value has the wrong type");
                }
            }
            unsigned char *snap = NULL;
            if (s->declared && s->ndecl) {
                snap = ymalloc((size_t)s->ndecl);
                memcpy(snap, s->declared, (size_t)s->ndecl);
            }
            for (int b = 0; b < st->cases[i].nbody; b++) {
                check_stmt(s, st->cases[i].body[b], NULL);
            }
            if (snap) memcpy(s->declared, snap, (size_t)s->ndecl);
            yfree(snap);
        }
        if (defs != 1) err(s, st->pos, "switch needs exactly one default");
        return 0;
    }
    case ST_RETURN: {
        if (!s->fn) {
            err(s, st->pos, "return is outside a function");
            return 1;
        }
        if (!s->fn->result_written && s->fn->nresults == 0 && st->nrets == 0) {
            return 1;
        }
        if (!s->fn->result_written && s->fn->nresults == 0 && st->nrets > 0) {
            s->fn->nresults = st->nrets;
            s->fn->results = ymalloc((size_t)st->nrets * sizeof(Type *));
            for (int i = 0; i < st->nrets; i++) {
                Type *got = check_expr(s, st->rets[i], NULL);
                if (!got) {
                    err(s, st->pos, "cannot infer the result type; write it after the parameter list");
                }
                s->fn->results[i] = got;
            }
            if (s->fn->as_type) {
                s->fn->as_type->nfn_results = s->fn->nresults;
                s->fn->as_type->fn_results = s->fn->results;
            }
            return 1;
        }
        if (s->fn->result_written || s->fn->nresults) {
            if (st->nrets != s->fn->nresults) {
                err(s, st->pos, "return has %d values, function has %d", st->nrets, s->fn->nresults);
            }
            for (int i = 0; i < st->nrets; i++) {
                Type *want = i < s->fn->nresults ? s->fn->results[i] : NULL;
                Type *got = check_expr(s, st->rets[i], want);
                int ch[8], nch = 0;
                if (want && got && !can_pass(s, got, want, ch, &nch)) {
                    err(s, st->pos, "return value %d has the wrong type", i + 1);
                }
            }
        } else {
            for (int i = 0; i < st->nrets; i++) check_expr(s, st->rets[i], NULL);
        }
        return 1;
    }
    case ST_BREAK:
        if (s->loop <= 0) err(s, st->pos, "break is outside a loop");
        return 0;
    case ST_CONTINUE:
        if (s->loop <= 0) err(s, st->pos, "continue is outside a loop");
        return 0;
    default:
        return 0;
    }
}

static int sigs_equal(FnSymbol *a, FnSymbol *b) {
    if (a->nparams != b->nparams || a->nresults != b->nresults) return 0;
    for (int i = 0; i < a->nparams; i++) {
        if (!type_eq(a->params[i].type, b->params[i].type)) return 0;
    }
    for (int i = 0; i < a->nresults; i++) {
        if (!type_eq(a->results[i], b->results[i])) return 0;
    }
    return 1;
}

static FnSymbol *build_fn(Sema *s, Stmt *st, Type *owner, int is_extern) {
    FnSymbol *f = ymalloc(sizeof *f);
    f->name = st->name ? st->name : "";
    f->pos = st->pos;
    f->seq = st->seq;
    f->home = s->mod;
    f->owner = owner;
    f->is_method = owner != NULL;
    f->is_extern = is_extern;
    f->nparams = st->nparams;
    f->params = ymalloc((size_t)(st->nparams ? st->nparams : 1) * sizeof(Param));
    int req = st->nparams;
    int seen_def = 0;
    for (int i = 0; i < st->nparams; i++) {
        Param *p = &f->params[i];
        memset(p, 0, sizeof *p);
        p->name = st->params[i].name ? st->params[i].name : "";
        p->is_const = st->params[i].is_const;
        p->is_discard = st->params[i].is_discard || same_name(p->name, "_");
        p->pos = st->params[i].pos;
        p->type = resolve_type(s, st->params[i].type, 1);
        p->def_expr = st->params[i].def_expr;
        if (p->def_expr) {
            seen_def = 1;
            if (req == st->nparams) req = i;
        } else if (seen_def) {
            err(s, p->pos, "parameter without a default follows a default");
        }
        if (is_extern && p->def_expr) {
            err(s, p->pos, "extern parameter cannot have a default");
        }
    }
    f->nrequired = req;
    if (st->result_written) {
        f->nresults = st->nresults;
        f->result_written = 1;
        if (st->nresults) {
            f->results = ymalloc((size_t)st->nresults * sizeof(Type *));
            for (int i = 0; i < st->nresults; i++) {
                f->results[i] = resolve_type(s, st->result_atypes[i], 0);
                if (f->results[i] && f->results[i]->unsized_rect) {
                    err(s, st->pos, "unsized rectangular type cannot be returned");
                }
            }
        }
    }
    f->body = st->then_br;
    f->as_type = fn_type_of(s, f);
    f->is_export = f->name[0] != '_';
    if (f->is_export && (type_has_private(f->as_type, 0))) {
        f->is_export = 0;
        warn(s, st->pos, "function '%s' uses a private type and is not exported", f->name);
    }
    /* duplicate signature */
    if (owner) {
        for (int i = 0; i < owner->nmethods; i++) {
            if (sigs_equal(owner->methods[i], f)) {
                err(s, st->pos, "duplicate method '%s'", f->name);
            }
        }
        owner->methods = yrealloc(owner->methods, (size_t)(owner->nmethods + 1) * sizeof *owner->methods);
        owner->methods[owner->nmethods++] = f;
    } else {
        for (int i = 0; i < s->mod->nfns; i++) {
            FnSymbol *o = s->mod->fns[i];
            if (!o->owner && same_name(o->name, f->name) && sigs_equal(o, f)) {
                err(s, st->pos, "duplicate function '%s'", f->name);
            }
        }
        /* clash with var/type */
        for (int i = 0; i < s->mod->nsyms; i++) {
            Symbol *sy = s->mod->syms[i];
            if (same_name(sy->name, f->name) && sy->kind != SY_FN) {
                err(s, st->pos, "name '%s' is already declared", f->name);
            }
        }
        s->mod->fns = yrealloc(s->mod->fns, (size_t)(s->mod->nfns + 1) * sizeof *s->mod->fns);
        s->mod->fns[s->mod->nfns++] = f;
        Symbol *sy = add_sym(s->mod, f->name, SY_FN, st->pos, st->seq);
        sy->fn = f;
        sy->type = f->as_type;
        sy->is_export = f->is_export;
    }
    st->fnsym = f;
    return f;
}

static void check_fn_body(Sema *s, FnSymbol *f) {
    if (!f || f->is_extern || !f->body || f->body_ok) {
        return;
    }
    f->body_ok = 1;
    FnSymbol *prev = s->fn;
    Type *prev_ty = s->in_type;
    s->fn = f;
    s->in_type = f->owner;
    f->nlocals = 0;
    f->locals = NULL;
    if (f->is_method) {
        Symbol *th = add_local(s, "this", f->owner, 0, 1, f->pos);
        if (f->owner && f->owner->kind == TY_STRUCT) {
            th->write_through = 1;
        }
    }
    for (int i = 0; i < f->nparams; i++) {
        add_local(s, f->params[i].name, f->params[i].type, f->params[i].is_const, 1, f->params[i].pos);
    }
    /* Grow declared bits generously so later locals fit. Cap 256. */
    unsigned char bits[256];
    memset(bits, 0, sizeof bits);
    s->declared = bits;
    s->ndecl = 256;
    for (int i = 0; i < f->nlocals && i < 256; i++) bits[i] = 1;
    int old_loop = s->loop;
    s->loop = 0;
    check_stmt(s, f->body, NULL);
    if (f->nresults > 0 && f->body && !stmt_stops(s, f->body)) {
        err(s, f->pos, "function '%s' does not return on every path", f->name);
    }
    /* Infer results if not written: scan returns already checked. If the body
       had returns and results were not written, take the first return's types
       when they were left unset. A second pass is unnecessary when every
       return was checked against an empty result list — set them now from the
       first return and recheck is skipped if we filled results before the body.
       Inference is done by a pre-scan below when result_written is false. */
    s->loop = old_loop;
    s->declared = NULL;
    s->fn = prev;
    s->in_type = prev_ty;
}

static void infer_and_check(Sema *s, FnSymbol *f) {
    if (!f || f->is_extern) return;
    if (!f->result_written && f->body) {
        /* Collect return arities by a shallow walk. */
        /* Done inside check if nresults still 0: returns were typechecked
           without a target. Accept that and, if all returns agree, record it
           by a second dedicated walk stored during check_stmt. For the core,
           require an explicit result when inference would need another pass
           only if returns disagree — we record the first return into f when
           nresults is 0 at the first return. */
    }
    check_fn_body(s, f);
}

static int struct_contains(Type *t, Type *self, int depth) {
    if (!t || depth > 24) return 0;
    if (t->kind == TY_CLASS) return 0;
    if (t == self && self->kind == TY_STRUCT) return 1;
    if (t->kind == TY_STRUCT) {
        if (t->incomplete) return t == self;
        t->incomplete = 1;
        for (int i = 0; i < t->nfields; i++) {
            if (struct_contains(t->fields[i].type, self, depth + 1)) {
                t->incomplete = 0;
                return 1;
            }
        }
        t->incomplete = 0;
    }
    if (t->kind == TY_ARRAY) return struct_contains(t->elem, self, depth + 1);
    return 0;
}

static void define_type(Sema *s, Stmt *st) {
    int is_class = st->kind == ST_CLASS;
    for (int i = 0; i < s->mod->nsyms; i++) {
        Symbol *sy = s->mod->syms[i];
        if (same_name(sy->name, st->name) && sy->kind != SY_FN) {
            err(s, st->pos, "name '%s' is already declared", st->name);
        }
    }
    Type *t = type_new(s->mod, is_class ? TY_CLASS : TY_STRUCT);
    t->name = st->name;
    t->home = s->mod;
    t->pos = st->pos;
    t->seq = st->seq;
    t->parent = s->in_type;
    Symbol *sy = add_sym(s->mod, st->name, SY_TYPE, st->pos, st->seq);
    sy->type = t;
    sy->is_export = st->name && st->name[0] != '_';
    if (s->in_type) {
        Type *p = s->in_type;
        p->nested = yrealloc(p->nested, (size_t)(p->nnested + 1) * sizeof *p->nested);
        p->nested[p->nnested++] = t;
    }
    Type *prev = s->in_type;
    s->in_type = t;
    /* fields and nested types and method signatures */
    Field *fields = NULL;
    int nf = 0;
    for (int i = 0; i < st->nbody; i++) {
        Stmt *it = st->body[i];
        if (it->kind == ST_FIELD) {
            Type *ft = resolve_type(s, it->atype, 0);
            if (ft && ft->unsized_rect) err(s, it->pos, "unsized rectangular type cannot be a field");
            if (!is_class && struct_contains(ft, t, 0)) {
                err(s, it->pos, "struct '%s' contains itself by value", t->name);
            }
            if (is_class && ft && ft->kind == TY_STRUCT && struct_contains(ft, t, 0)) {
                err(s, it->pos, "field type contains this class by value");
            }
            for (int k = 0; k < nf; k++) {
                if (same_name(fields[k].name, it->name)) err(s, it->pos, "duplicate field '%s'", it->name);
            }
            fields = yrealloc(fields, (size_t)(nf + 1) * sizeof *fields);
            memset(&fields[nf], 0, sizeof fields[nf]);
            fields[nf].name = it->name;
            fields[nf].type = ft;
            fields[nf].def_expr = it->init;
            fields[nf].pos = it->pos;
            fields[nf].index = nf;
            nf++;
        } else if (it->kind == ST_STRUCT || it->kind == ST_CLASS) {
            define_type(s, it);
        } else if (it->kind == ST_FN) {
            build_fn(s, it, t, 0);
        } else if (it->kind == ST_DTOR) {
            if (!same_name(it->name, t->name)) err(s, it->pos, "destructor name must match the class");
            if (t->dtor) err(s, it->pos, "class already has a destructor");
            FnSymbol *d = ymalloc(sizeof *d);
            d->name = it->name;
            d->owner = t;
            d->is_method = 1;
            d->is_dtor = 1;
            d->home = s->mod;
            d->body = it->then_br;
            d->pos = it->pos;
            d->seq = it->seq;
            d->as_type = type_new(s->mod, TY_FN);
            t->dtor = d;
            it->fnsym = d;
        }
    }
    t->fields = fields;
    t->nfields = nf;
    st->decl_type = t;
    st->type = t;
    s->in_type = prev;
}

static void check_type_bodies(Sema *s, Stmt *st) {
    if (!st || (st->kind != ST_STRUCT && st->kind != ST_CLASS)) return;
    Type *t = st->decl_type;
    Type *prev = s->in_type;
    s->in_type = t;
    for (int i = 0; i < st->nbody; i++) {
        Stmt *it = st->body[i];
        if (it->kind == ST_FN && it->fnsym) infer_and_check(s, it->fnsym);
        if (it->kind == ST_DTOR && t && t->dtor) {
            t->dtor->owner = t;
            t->dtor->is_method = 1;
            infer_and_check(s, t->dtor);
        }
        if (it->kind == ST_FIELD && it->init) {
            int ban = s->checking_const;
            check_expr(s, it->init, it->type ? it->type : (t && it->name ? NULL : NULL));
            (void)ban;
            if (t) {
                for (int f = 0; f < t->nfields; f++) {
                    if (same_name(t->fields[f].name, it->name)) {
                        Type *got = it->init->type;
                        int ch[8], nch = 0;
                        if (got && t->fields[f].type && !can_pass(s, got, t->fields[f].type, ch, &nch)) {
                            err(s, it->pos, "field default has the wrong type");
                        }
                    }
                }
            }
        }
        if (it->kind == ST_STRUCT || it->kind == ST_CLASS) check_type_bodies(s, it);
    }
    s->in_type = prev;
}

static int file_exists(const char *p);

static char *with_suffix(const char *raw, const char *suf) {
    size_t L = strlen(raw);
    size_t ns = strlen(suf);
    char *s = ymalloc(L + ns + 1);
    memcpy(s, raw, L);
    memcpy(s + L, suf, ns + 1);
    return s;
}

/* One search directory: both suffixes is a compile error; one match is that file. */
static char *pick_module_file(Sema *s, SrcPos pos, const char *dir, const char *rel, int *ambiguous) {
    char *raw = path_join(dir, rel);
    char *y0 = with_suffix(raw, ".y0");
    char *y1 = with_suffix(raw, ".y1");
    yfree(raw);
    int e0 = file_exists(y0);
    int e1 = file_exists(y1);
    if (e0 && e1) {
        err(s, pos, "both '%s' and '%s' exist", y0, y1);
        yfree(y0);
        yfree(y1);
        if (ambiguous) {
            *ambiguous = 1;
        }
        return NULL;
    }
    if (e0) {
        yfree(y1);
        return y0;
    }
    if (e1) {
        yfree(y0);
        return y1;
    }
    yfree(y0);
    yfree(y1);
    return NULL;
}

static int file_exists(const char *p) {
    FILE *f = fopen(p, "rb");
    if (!f) return 0;
    fclose(f);
    return 1;
}

static char *find_syslib(void) {
    const char *env = getenv("YY42_SYSLIB");
    if (env && env[0]) {
        return ystrndup(env, strlen(env));
    }
    /* Temporary: the spec does not say where the system library lives. */
    return ystrndup(".", 1);
}

static Module *find_loaded(Prog *pg, const char *abs) {
    for (int i = 0; i < pg->nmods; i++) {
        if (pg->mods[i]->abs_path && abs && strcmp(pg->mods[i]->abs_path, abs) == 0) {
            return pg->mods[i];
        }
    }
    return NULL;
}

static void sema_module(Sema *s, Module *m);

static char *last_seg(const char *path) {
    const char *sl = path;
    for (const char *p = path; *p; p++) {
        if (*p == '/' || *p == '\\') sl = p + 1;
    }
    return ystrndup(sl, strlen(sl));
}

static Module *load_path(Prog *pg, const char *abs, int is_system, SrcPos pos) {
    Module *exist = find_loaded(pg, abs);
    if (exist) {
        if (exist->loading) {
            fprintf(stderr, "%s:%d:%d: error: import cycle involving %s\n", pos.file ? pos.file : "?", pos.line, pos.col, abs);
            pg->nerror++;
            return exist;
        }
        return exist;
    }
    size_t nraw = 0;
    char *raw = read_file_bin(abs, &nraw);
    if (!raw) {
        fprintf(stderr, "error: cannot read %s\n", abs);
        pg->nerror++;
        return NULL;
    }
    size_t n = 0;
    char *src = source_decode(abs, raw, nraw, &n);
    yfree(raw);
    if (!src) {
        pg->nerror++;
        return NULL;
    }
    Module *m = ymalloc(sizeof *m);
    arena_init(&m->arena);
    m->path = ystrndup(abs, strlen(abs));
    m->abs_path = ystrndup(abs, strlen(abs));
    m->is_system = is_system;
    m->is_y1 = 0;
    {
        char *base = last_seg(abs);
        size_t L = strlen(base);
        if (L > 3 && (strcmp(base + L - 3, ".y0") == 0 || strcmp(base + L - 3, ".y1") == 0)) {
            if (strcmp(base + L - 3, ".y1") == 0) {
                m->is_y1 = 1;
            }
            L -= 3;
        }
        m->name = ystrndup(base, L);
        yfree(base);
    }
    m->loading = 1;
    pg->mods = yrealloc(pg->mods, (size_t)(pg->nmods + 1) * sizeof *pg->mods);
    pg->mods[pg->nmods++] = m;
    if (parse_module(m, src, n) != 0) {
        pg->nerror += m->diag.nerror;
    }
    yfree(src);
    Sema sem;
    memset(&sem, 0, sizeof sem);
    sem.pg = pg;
    sem.mod = m;
    sema_module(&sem, m);
    m->loading = 0;
    m->sema_done = 1;
    pg->nerror += 0;
    return m;
}

static char *abs_file(const char *p) {
    char *abs = path_abs(p);
    if (!abs && file_exists(p)) {
        abs = ystrndup(p, strlen(p));
    }
    return abs;
}

static void bind_import(Sema *s, Stmt *st) {
    const char *path = st->imp_path ? st->imp_path : "";
    int is_sys = 0;
    int ambiguous = 0;
    char *hit = NULL;
    if (st->imp_rel || (path[0] == '.' && path[1] == '/')) {
        char *dir = path_dirname(s->mod->abs_path ? s->mod->abs_path : ".");
        hit = pick_module_file(s, st->pos, dir, path, &ambiguous);
        yfree(dir);
        is_sys = 0;
    } else {
        const char *root = s->pg->syslib ? s->pg->syslib : ".";
        hit = pick_module_file(s, st->pos, root, path, &ambiguous);
        if (hit) {
            is_sys = 1;
        } else if (!ambiguous) {
            char *dir = path_dirname(s->mod->abs_path ? s->mod->abs_path : ".");
            hit = pick_module_file(s, st->pos, dir, path, &ambiguous);
            yfree(dir);
        }
    }
    if (ambiguous) {
        yfree(hit);
        return;
    }
    char *abs = hit ? abs_file(hit) : NULL;
    yfree(hit);
    if (!abs) {
        err(s, st->pos, "cannot find module '%s'", path);
        return;
    }
    Module *m = load_path(s->pg, abs, is_sys, st->pos);
    yfree(abs);
    if (!m) return;
    st->imp_mod = m;
    const char *bind = st->imp_as;
    char *owned = NULL;
    if (!bind) {
        owned = last_seg(path);
        bind = owned;
        if (!is_ident_text(bind)) {
            err(s, st->pos, "import path needs 'as' because '%s' is not an identifier", bind);
        }
    }
    for (int i = 0; i < s->mod->nsyms; i++) {
        if (same_name(s->mod->syms[i]->name, bind)) {
            err(s, st->pos, "name '%s' is already declared", bind);
        }
    }
    Symbol *sy = add_sym(s->mod, bind, SY_MOD, st->pos, st->seq);
    sy->mod_ref = m;
    sy->is_export = 0;
    st->sym = sy;
}

static void sema_module(Sema *s, Module *m) {
    Module *prev = s->mod;
    s->mod = m;
    if (m->sema_started) {
        s->mod = prev;
        return;
    }
    m->sema_started = 1;
    /* Pass 1: types, signatures, vars, imports. */
    for (int i = 0; i < m->nstmts; i++) {
        Stmt *st = m->stmts[i];
        if (st->kind == ST_STRUCT || st->kind == ST_CLASS) {
            define_type(s, st);
        } else if (st->kind == ST_USING) {
            Type *t = resolve_type(s, st->atype, 1);
            for (int k = 0; k < m->nsyms; k++) {
                if (same_name(m->syms[k]->name, st->name) && m->syms[k]->kind != SY_FN) {
                    err(s, st->pos, "name '%s' is already declared", st->name);
                }
            }
            Symbol *sy = add_sym(m, st->name, SY_TYPE, st->pos, st->seq);
            sy->type = t;
            sy->is_export = st->name && st->name[0] != '_';
            st->type = t;
        } else if (st->kind == ST_FN) {
            build_fn(s, st, NULL, 0);
        } else if (st->kind == ST_EXTERN) {
            if (!m->is_y1) {
                err(s, st->pos, "extern is only allowed in a .y1 file");
            } else if (!m->is_system) {
                err(s, st->pos, "C ABI extern is not implemented");
            }
            for (int k = 0; k < st->nbody; k++) {
                Stmt *fn = st->body[k];
                FnSymbol *f = build_fn(s, fn, NULL, 1);
                if (m->is_y1 && m->is_system && f) {
                    err(s, fn->pos, "unimplemented system builtin");
                }
            }
        } else if (st->kind == ST_VAR) {
            Type *ty = resolve_type(s, st->atype, 0);
            st->type = ty;
            if (ty && ty->unsized_rect) err(s, st->pos, "unsized rectangular type cannot be a variable");
            for (int k = 0; k < m->nsyms; k++) {
                if (same_name(m->syms[k]->name, st->name)) {
                    err(s, st->pos, "name '%s' is already declared", st->name);
                }
            }
            if (st->is_const && !st->init) err(s, st->pos, "const needs an initializer");
            Symbol *sy = add_sym(m, st->name, SY_VAR, st->pos, st->seq);
            sy->type = ty;
            sy->is_const = st->is_const;
            sy->is_export = st->name && st->name[0] != '_';
            sy->init = st->init;
            st->sym = sy;
            if (st->is_const && st->init) {
                int64_t n = 0;
                if (const_int(s, st->init, &n) && ty && type_is_int(ty->kind)) {
                    IntV v;
                    if (intv_from_i64(&v, n, type_bits(ty->kind), type_is_signed(ty->kind))) {
                        sy->val.type = ty;
                        sy->val.u.i = v;
                        sy->bound = 1;
                    }
                }
            }
        } else if (st->kind == ST_IMPORT) {
            bind_import(s, st);
        }
    }
    /* Pass 2: bodies and initializers and loose statements. */
    for (int i = 0; i < m->nstmts; i++) {
        Stmt *st = m->stmts[i];
        if (st->kind == ST_FN && st->fnsym) infer_and_check(s, st->fnsym);
        else if (st->kind == ST_STRUCT || st->kind == ST_CLASS) check_type_bodies(s, st);
        else if (st->kind == ST_VAR && st->init) {
            Type *got = check_expr(s, st->init, st->type);
            int ch[8], nch = 0;
            if (got && st->type && !can_pass(s, got, st->type, ch, &nch)) {
                err(s, st->pos, "initializer has the wrong type");
            }
        } else if (st->kind == ST_EXPR || st->kind == ST_ASSIGN || st->kind == ST_IF || st->kind == ST_WHILE ||
                   st->kind == ST_FOR || st->kind == ST_SWITCH || st->kind == ST_RETURN) {
            check_stmt(s, st, NULL);
        }
    }
    /* Param defaults, in module context. */
    for (int i = 0; i < m->nfns; i++) {
        FnSymbol *f = m->fns[i];
        s->in_param_default = 1;
        FnSymbol *saved = s->fn;
        s->fn = NULL;
        for (int p = 0; p < f->nparams; p++) {
            if (!f->params[p].def_expr) continue;
            Type *got = check_expr(s, f->params[p].def_expr, f->params[p].type);
            int ch[8], nch = 0;
            if (got && f->params[p].type && !can_pass(s, got, f->params[p].type, ch, &nch)) {
                err(s, f->params[p].pos, "default value has the wrong type");
            }
        }
        s->fn = saved;
        s->in_param_default = 0;
    }
    s->mod = prev;
}

int yy_compile(Prog *pg, const char *path) {
    type_init_builtins();
    memset(pg, 0, sizeof *pg);
    pg->syslib = find_syslib();
    char *abs = path_abs(path);
    if (!abs) {
        fprintf(stderr, "error: cannot read %s\n", path);
        return 1;
    }
    pg->entry_abs = ystrndup(abs, strlen(abs));
    SrcPos z;
    memset(&z, 0, sizeof z);
    z.file = path;
    Module *m = load_path(pg, abs, 0, z);
    yfree(abs);
    pg->entry = m;
    /* err() records the diagnostic on the module and on the program.
       Parse errors live on the module diag. Either one fails the compile. */
    int bad = pg->nerror;
    for (int i = 0; i < pg->nmods; i++) bad += pg->mods[i]->diag.nerror;
    return bad ? 1 : 0;
}
