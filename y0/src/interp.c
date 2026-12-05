#include "interp.h"
#include "lex.h"

#include <math.h>
#include <setjmp.h>
#include <string.h>

struct Obj {
    Obj *next;
    int kind; /* 1 str, 2 array, 3 struct */
    int rc;
    int mark;
    union {
        struct {
            uint16_t *u;
            int32_t n;
        } str;
        struct {
            Type *elem;
            int rank;
            int32_t dims[8];
            int64_t nelems;
            int dynamic;
            int is_rect;
            int is_view;
            int runtime_shape;
            Val *elems;
            Obj *owner;
        } arr;
        struct {
            Type *ty;
            Val *fields;
            int n;
        } st;
    } u;
};

struct ClassObj {
    ClassObj *next;
    Type *type;
    Val *fields;
    int alive;
    int mark;
    int dtor_ran;
    int pinned;
    uint32_t serial;
};

typedef struct Frame {
    struct Frame *up;
    FnSymbol *fn;
    Val *slot;
    unsigned char *bound;
    int n;
} Frame;

typedef struct Exec {
    Prog *pg;
    Frame *fr;
    jmp_buf jmp;
    int alive_jmp;
    int flow; /* 0 go, 1 return, 2 break, 3 continue */
    Val rets[8];
    int nrets;
    int depth;
    char **sargs;
    int nsargs;
    Obj *objs;
    ClassObj *classes;
    uint32_t serial;
    int gc_lock;
    int inhibit_gc;
    ClassObj **pin;
    int npin;
    Val *roots;
    int nroots;
    int rootcap;
    int dtor_fail;
    int dtor_resurrect;
} Exec;

static Exec *g_ex;

#if defined(__GNUC__)
__attribute__((noreturn))
#endif
static void rt(SrcPos pos, const char *msg) {
    if (pos.file) {
        fprintf(stderr, "%s:%d:%d: runtime error: %s\n", pos.file, pos.line, pos.col, msg);
    } else {
        fprintf(stderr, "runtime error: %s\n", msg);
    }
    fflush(stderr);
    if (g_ex && g_ex->alive_jmp) {
        longjmp(g_ex->jmp, 1);
    }
    exit(1);
}

static Val vnil(void) {
    Val v;
    memset(&v, 0, sizeof v);
    return v;
}

static void obj_link(Exec *e, Obj *o) {
    o->next = e->objs;
    e->objs = o;
    o->rc = 1;
}

static Obj *new_obj(Exec *e, int kind) {
    Obj *o = ymalloc(sizeof *o);
    o->kind = kind;
    obj_link(e, o);
    return o;
}

static void val_drop(Val v);

static void obj_free(Obj *o) {
    if (!o || o->rc < 0) {
        return;
    }
    o->rc = -1;
    if (o->kind == 1) {
        yfree(o->u.str.u);
    } else if (o->kind == 2) {
        if (!o->u.arr.is_view && o->u.arr.elems) {
            int64_t n = o->u.arr.nelems;
            for (int64_t i = 0; i < n; i++) {
                val_drop(o->u.arr.elems[i]);
            }
            yfree(o->u.arr.elems);
        }
        if (o->u.arr.is_view && o->u.arr.owner) {
            o->u.arr.owner->rc--;
            if (o->u.arr.owner->rc == 0) {
                obj_free(o->u.arr.owner);
            }
        }
    } else if (o->kind == 3 && o->u.st.fields) {
        for (int i = 0; i < o->u.st.n; i++) {
            val_drop(o->u.st.fields[i]);
        }
        yfree(o->u.st.fields);
    }
}

static void obj_decref(Obj *o) {
    if (!o) {
        return;
    }
    o->rc--;
    if (o->rc <= 0) {
        obj_free(o);
    }
}

static void obj_incref(Obj *o) {
    if (o) {
        o->rc++;
    }
}

static void val_drop(Val v) {
    if (!v.type) {
        return;
    }
    if (v.type->kind == TY_STR || v.type->kind == TY_ARRAY || v.type->kind == TY_STRUCT) {
        obj_decref(v.u.obj);
    }
}

static Val val_clone(Val v) {
    if (v.type && (v.type->kind == TY_STR || v.type->kind == TY_ARRAY || v.type->kind == TY_STRUCT)) {
        obj_incref(v.u.obj);
    }
    return v;
}

static int64_t prod_dims(const int32_t *d, int n) {
    int64_t p = 1;
    for (int i = 0; i < n; i++) {
        p *= d[i];
    }
    return p;
}

static Val default_val(Exec *e, Type *t);

static Obj *make_array(Exec *e, Type *elem, int rank, const int32_t *dims, int dynamic, int is_rect) {
    Obj *o = new_obj(e, 2);
    o->u.arr.elem = elem;
    o->u.arr.rank = rank;
    o->u.arr.dynamic = dynamic;
    o->u.arr.is_rect = is_rect;
    for (int i = 0; i < rank && i < 8; i++) {
        o->u.arr.dims[i] = dims ? dims[i] : 0;
    }
    int64_t n = dynamic ? 0 : prod_dims(o->u.arr.dims, rank);
    o->u.arr.nelems = n;
    if (n > 0) {
        if ((uint64_t)n > (SIZE_MAX / sizeof(Val))) {
            rt((SrcPos){0}, "array is too large");
        }
        o->u.arr.elems = ymalloc((size_t)n * sizeof(Val));
        for (int64_t i = 0; i < n; i++) {
            o->u.arr.elems[i] = default_val(e, elem);
        }
    }
    return o;
}

static Obj *make_struct(Exec *e, Type *t) {
    Obj *o = new_obj(e, 3);
    o->u.st.ty = t;
    o->u.st.n = t->nfields;
    o->u.st.fields = ymalloc((size_t)(t->nfields ? t->nfields : 1) * sizeof(Val));
    for (int i = 0; i < t->nfields; i++) {
        o->u.st.fields[i] = default_val(e, t->fields[i].type);
    }
    return o;
}

static Obj *make_str_units(Exec *e, const uint16_t *u, int32_t n) {
    Obj *o = new_obj(e, 1);
    o->u.str.n = n;
    o->u.str.u = ymalloc((size_t)(n + 1) * sizeof(uint16_t));
    if (n && u) {
        memcpy(o->u.str.u, u, (size_t)n * sizeof(uint16_t));
    }
    o->u.str.u[n] = 0;
    return o;
}

static int utf8_to_u16(const char *s, size_t n, uint16_t **out, int32_t *outn) {
    uint16_t *b = NULL;
    size_t len = 0, cap = 0;
    size_t i = 0;
    while (i < n) {
        size_t adv = 0;
        int cp = utf8_decode((const unsigned char *)s + i, n - i, &adv);
        if (cp < 0) {
            yfree(b);
            return -1;
        }
        i += adv;
        uint16_t tmp[2];
        int k = 1;
        if (cp > 0xFFFF) {
            cp -= 0x10000;
            tmp[0] = (uint16_t)(0xD800 + ((cp >> 10) & 0x3FF));
            tmp[1] = (uint16_t)(0xDC00 + (cp & 0x3FF));
            k = 2;
        } else {
            tmp[0] = (uint16_t)cp;
        }
        if (len + (size_t)k + 1 > cap) {
            cap = cap ? cap * 2 : 16;
            b = yrealloc(b, cap * sizeof(uint16_t));
        }
        for (int t = 0; t < k; t++) {
            b[len++] = tmp[t];
        }
    }
    if ((int64_t)len > 2147483647LL) {
        yfree(b);
        return -1;
    }
    *out = b;
    *outn = (int32_t)len;
    return 0;
}

static int u16_to_utf8(const uint16_t *u, int32_t n, char **out, size_t *outn) {
    char *b = NULL;
    size_t len = 0, cap = 0;
    for (int32_t i = 0; i < n; i++) {
        uint32_t cp = u[i];
        if (cp >= 0xD800 && cp <= 0xDBFF) {
            if (i + 1 >= n) {
                yfree(b);
                return -1;
            }
            uint32_t lo = u[++i];
            if (lo < 0xDC00 || lo > 0xDFFF) {
                yfree(b);
                return -1;
            }
            cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
        } else if (cp >= 0xDC00 && cp <= 0xDFFF) {
            yfree(b);
            return -1;
        }
        unsigned char tmp[4];
        int k = utf8_encode(cp, tmp);
        if (k < 0) {
            yfree(b);
            return -1;
        }
        if (len + (size_t)k + 1 > cap) {
            cap = cap ? cap * 2 : 32;
            b = yrealloc(b, cap);
        }
        memcpy(b + len, tmp, (size_t)k);
        len += (size_t)k;
    }
    if (len + 1 > cap) {
        b = yrealloc(b, len + 1);
    }
    if (!b) {
        b = ymalloc(1);
    }
    b[len] = 0;
    *out = b;
    *outn = len;
    return 0;
}

static Val default_val(Exec *e, Type *t) {
    Val v = vnil();
    if (!t) {
        return v;
    }
    v.type = t;
    if (type_is_int(t->kind)) {
        intv_zero(&v.u.i, type_bits(t->kind), type_is_signed(t->kind));
        return v;
    }
    if (t->kind == TY_F32) {
        v.u.f32 = 0;
        return v;
    }
    if (t->kind == TY_F64) {
        v.u.f64 = 0;
        return v;
    }
    if (t->kind == TY_BOOL) {
        v.u.b = false;
        return v;
    }
    if (t->kind == TY_CHAR) {
        v.u.ch = -1;
        return v;
    }
    if (t->kind == TY_STR) {
        v.u.obj = make_str_units(e, NULL, 0);
        return v;
    }
    if (t->kind == TY_CLASS || t->kind == TY_FN) {
        v.u.cls = NULL;
        v.u.fn = NULL;
        return v;
    }
    if (t->kind == TY_ARRAY) {
        if (t->dynamic || t->unsized_rect || t->runtime_shape) {
            v.u.obj = make_array(e, t->elem, 1, NULL, 1, 0);
            v.u.obj->u.arr.dynamic = t->dynamic;
            return v;
        }
        v.u.obj = make_array(e, t->elem, t->rank, t->dims, 0, t->is_rect);
        return v;
    }
    if (t->kind == TY_STRUCT) {
        v.u.obj = make_struct(e, t);
        return v;
    }
    return v;
}

static Val deep_copy(Exec *e, Val v);

static Val deep_copy(Exec *e, Val v) {
    if (!v.type) {
        return v;
    }
    if (v.type->kind == TY_STR && v.u.obj) {
        Val n = vnil();
        n.type = v.type;
        n.u.obj = make_str_units(e, v.u.obj->u.str.u, v.u.obj->u.str.n);
        return n;
    }
    if (v.type->kind == TY_ARRAY && v.u.obj) {
        Obj *a = v.u.obj;
        Val n = vnil();
        n.type = v.type;
        Obj *o = make_array(e, a->u.arr.elem, a->u.arr.rank, a->u.arr.dims, a->u.arr.dynamic, a->u.arr.is_rect);
        o->u.arr.runtime_shape = a->u.arr.runtime_shape;
        if (a->u.arr.dynamic) {
            o->u.arr.nelems = 0;
            yfree(o->u.arr.elems);
            o->u.arr.elems = NULL;
            if (a->u.arr.nelems > 0) {
                o->u.arr.elems = ymalloc((size_t)a->u.arr.nelems * sizeof(Val));
                o->u.arr.nelems = a->u.arr.nelems;
                o->u.arr.dims[0] = (int32_t)a->u.arr.nelems;
            }
        }
        for (int64_t i = 0; i < a->u.arr.nelems; i++) {
            o->u.arr.elems[i] = deep_copy(e, a->u.arr.elems[i]);
        }
        n.u.obj = o;
        return n;
    }
    if (v.type->kind == TY_STRUCT && v.u.obj) {
        Val n = vnil();
        n.type = v.type;
        n.u.obj = make_struct(e, v.u.obj->u.st.ty);
        for (int i = 0; i < v.u.obj->u.st.n; i++) {
            val_drop(n.u.obj->u.st.fields[i]);
            n.u.obj->u.st.fields[i] = deep_copy(e, v.u.obj->u.st.fields[i]);
        }
        return n;
    }
    return val_clone(v);
}

static int int_fits_to(const IntV *src, Type *to, IntV *dst) {
    return intv_convert(dst, src, type_bits(to->kind), type_is_signed(to->kind));
}

static Val eval(Exec *e, Expr *x, Type *expect);

static Val convert_to(Exec *e, Val v, Type *to, const int *chain, int nchain, SrcPos pos) {
    if (!to) {
        return v;
    }
    if (nchain > 0 && v.type && (v.type->kind == TY_STRUCT || v.type->kind == TY_CLASS)) {
        Val cur = v;
        int owned = 1;
        for (int i = 0; i < nchain; i++) {
            int fi = chain[i];
            if (cur.type->kind == TY_CLASS) {
                if (!cur.u.cls || !cur.u.cls->alive) {
                    rt(pos, "nil class");
                }
                Val next = val_clone(cur.u.cls->fields[fi]);
                if (owned && i > 0) {
                    val_drop(cur);
                }
                cur = next;
                owned = 1;
            } else if (cur.type->kind == TY_STRUCT && cur.u.obj) {
                Val next = val_clone(cur.u.obj->u.st.fields[fi]);
                if (owned && i > 0) {
                    val_drop(cur);
                }
                cur = next;
                owned = 1;
            } else {
                rt(pos, "field chain failed");
            }
        }
        if (owned && nchain && v.type != cur.type) {
            val_drop(v);
        }
        v = cur;
    }
    if (!v.type) {
        v.type = to;
        return v;
    }
    if (type_eq(v.type, to) || v.type == to) {
        return v;
    }
    if (v.type->kind == TY_CLASS && to->kind == TY_CLASS && v.u.cls == NULL) {
        v.type = to;
        return v;
    }
    if (type_is_int(v.type->kind) && type_is_int(to->kind)) {
        IntV d;
        if (!int_fits_to(&v.u.i, to, &d)) {
            rt(pos, "integer conversion out of range");
        }
        v.u.i = d;
        v.type = to;
        return v;
    }
    if (type_is_int(v.type->kind) && type_is_float(to->kind)) {
        double d = 0;
        if (to->kind == TY_F64) {
            if (!intv_to_f64_exact(&v.u.i, &d)) rt(pos, "integer is not exactly representable as f64");
            v.u.f64 = d == 0 ? 0 : d;
        } else {
            float f = 0;
            if (!intv_to_f32_exact(&v.u.i, &f)) rt(pos, "integer is not exactly representable as f32");
            v.u.f32 = f == 0 ? 0 : f;
        }
        v.type = to;
        return v;
    }
    if (type_is_float(v.type->kind) && type_is_int(to->kind)) {
        double d = v.type->kind == TY_F32 ? (double)v.u.f32 : v.u.f64;
        IntV iv;
        if (!intv_from_f64_trunc(&iv, d, type_bits(to->kind), type_is_signed(to->kind))) {
            rt(pos, "float conversion out of range");
        }
        v.u.i = iv;
        v.type = to;
        return v;
    }
    if (v.type->kind == TY_F32 && to->kind == TY_F64) {
        v.u.f64 = (double)v.u.f32;
        if (v.u.f64 == 0) v.u.f64 = 0;
        v.type = to;
        return v;
    }
    if (v.type->kind == TY_F64 && to->kind == TY_F32) {
        float f = (float)v.u.f64;
        if (!isfinite(f)) rt(pos, "f64 to f32 is not finite");
        double back = (double)f;
        if (back != v.u.f64) rt(pos, "f64 to f32 is not exact");
        v.u.f32 = f == 0 ? 0 : f;
        v.type = to;
        return v;
    }
    if (v.type->kind == TY_BOOL && type_is_int(to->kind)) {
        IntV iv;
        intv_from_i64(&iv, v.u.b ? 1 : 0, type_bits(to->kind), type_is_signed(to->kind));
        v.u.i = iv;
        v.type = to;
        return v;
    }
    if (v.type->kind == TY_CHAR && (to->kind == TY_U32 || to->kind == TY_I64)) {
        if (v.u.ch < 0) rt(pos, "conversion of the empty character is not specified");
        IntV iv;
        intv_from_i64(&iv, v.u.ch, type_bits(to->kind), type_is_signed(to->kind));
        v.u.i = iv;
        v.type = to;
        return v;
    }
    if ((v.type->kind == TY_U32 || v.type->kind == TY_I64) && to->kind == TY_CHAR) {
        int64_t n = 0;
        if (!intv_to_i64(&v.u.i, &n) || n < 0 || n > 0x10FFFF || (n >= 0xD800 && n <= 0xDFFF)) {
            rt(pos, "value is not a Unicode scalar");
        }
        v.u.ch = (int32_t)n;
        v.type = to;
        return v;
    }
    if (v.type->kind == TY_CHAR && to->kind == TY_STR) {
        if (v.u.ch < 0) rt(pos, "conversion of the empty character is not specified");
        uint16_t u[2];
        int32_t n = 1;
        uint32_t cp = (uint32_t)v.u.ch;
        if (cp > 0xFFFF) {
            cp -= 0x10000;
            u[0] = (uint16_t)(0xD800 + ((cp >> 10) & 0x3FF));
            u[1] = (uint16_t)(0xDC00 + (cp & 0x3FF));
            n = 2;
        } else {
            u[0] = (uint16_t)cp;
        }
        Val s = vnil();
        s.type = to;
        s.u.obj = make_str_units(e, u, n);
        return s;
    }
    if (v.type->kind == TY_STR && to->kind == TY_ARRAY && to->dynamic && to->elem && to->elem->kind == TY_U8) {
        char *bytes = NULL;
        size_t nb = 0;
        if (!v.u.obj || u16_to_utf8(v.u.obj->u.str.u, v.u.obj->u.str.n, &bytes, &nb) != 0) {
            rt(pos, "string is not valid Unicode");
        }
        if (nb > 2147483647u) {
            yfree(bytes);
            rt(pos, "string is too long");
        }
        Obj *o = make_array(e, to->elem, 1, NULL, 1, 0);
        if (nb > 0) {
            o->u.arr.elems = ymalloc(nb * sizeof(Val));
            o->u.arr.nelems = (int64_t)nb;
            o->u.arr.dims[0] = (int32_t)nb;
            for (size_t i = 0; i < nb; i++) {
                Val b = vnil();
                b.type = to->elem;
                if (!intv_from_u64(&b.u.i, (unsigned char)bytes[i], 8, false)) {
                    yfree(bytes);
                    rt(pos, "byte out of range");
                }
                o->u.arr.elems[i] = b;
            }
        }
        yfree(bytes);
        val_drop(v);
        Val out = vnil();
        out.type = to;
        out.u.obj = o;
        return out;
    }
    if (to->kind == TY_STR && v.type->kind == TY_ARRAY && v.type->dynamic && v.type->elem &&
        v.type->elem->kind == TY_U8 && v.u.obj) {
        int64_t n = v.u.obj->u.arr.nelems;
        if (n < 0 || n > 2147483647LL) {
            rt(pos, "array is too long");
        }
        char *bytes = ymalloc((size_t)n + 1);
        for (int64_t i = 0; i < n; i++) {
            uint64_t u = 0;
            if (!intv_to_u64(&v.u.obj->u.arr.elems[i].u.i, &u) || u > 255) {
                yfree(bytes);
                rt(pos, "byte out of range");
            }
            bytes[i] = (char)u;
        }
        bytes[n] = 0;
        uint16_t *units = NULL;
        int32_t un = 0;
        if (utf8_to_u16(bytes, (size_t)n, &units, &un) != 0) {
            yfree(bytes);
            rt(pos, "bytes are not valid UTF-8");
        }
        yfree(bytes);
        Val out = vnil();
        out.type = to;
        out.u.obj = make_str_units(e, units, un);
        yfree(units);
        val_drop(v);
        return out;
    }
    if (v.type->kind == TY_ARRAY && to->kind == TY_ARRAY && type_eq(v.type->elem, to->elem)) {
        if (to->unsized_rect || to->dynamic || to->runtime_shape || v.type->dynamic || v.type->runtime_shape) {
            v.type = to;
            return v;
        }
    }
    rt(pos, "value has the wrong type");
    return v;
}

static Val eval(Exec *e, Expr *x, Type *expect);
static void exec_stmt(Exec *e, Stmt *st);
static void gc(Exec *e);

static int truth(Val v, SrcPos pos) {
    if (!v.type || v.type->kind != TY_BOOL) {
        rt(pos, "condition is not bool");
    }
    int b = v.u.b;
    return b;
}

static int32_t as_i32(Exec *e, Val v, SrcPos pos) {
    Val c = convert_to(e, v, type_builtin(TY_I32), NULL, 0, pos);
    int64_t n = 0;
    if (!intv_to_i64(&c.u.i, &n)) {
        rt(pos, "index out of range");
    }
    return (int32_t)n;
}

static int32_t norm_ix(int32_t i, int32_t n, SrcPos pos) {
    if (i < 0) {
        if (n > 0 && i < -n) {
            rt(pos, "index out of range");
        }
        i = n + i;
    }
    if (i < 0 || i >= n) {
        rt(pos, "index out of range");
    }
    return i;
}

static int64_t flat_of(Obj *a, const int32_t *ix, int n, SrcPos pos) {
    if (n > a->u.arr.rank) {
        rt(pos, "too many indices");
    }
    int64_t stride = 1;
    for (int i = a->u.arr.rank - 1; i >= n; i--) {
        stride *= a->u.arr.dims[i];
    }
    int64_t off = 0;
    for (int i = n - 1; i >= 0; i--) {
        int32_t dim = a->u.arr.dims[i];
        int32_t k = norm_ix(ix[i], dim, pos);
        off += (int64_t)k * stride;
        if (i > 0) {
            stride *= dim;
        }
    }
    return off;
}

static void copy_into(Exec *e, Obj *dst, Obj *src, SrcPos pos) {
    if (!dst || !src) {
        rt(pos, "missing value");
    }
    if (dst->kind == 1 && src->kind == 1) {
        uint16_t *u = ymalloc((size_t)(src->u.str.n + 1) * sizeof(uint16_t));
        if (src->u.str.n) {
            memcpy(u, src->u.str.u, (size_t)src->u.str.n * sizeof(uint16_t));
        }
        u[src->u.str.n] = 0;
        yfree(dst->u.str.u);
        dst->u.str.u = u;
        dst->u.str.n = src->u.str.n;
        return;
    }
    if (dst->kind == 3 && src->kind == 3) {
        int n = dst->u.st.n < src->u.st.n ? dst->u.st.n : src->u.st.n;
        for (int i = 0; i < n; i++) {
            Val c = deep_copy(e, src->u.st.fields[i]);
            val_drop(dst->u.st.fields[i]);
            dst->u.st.fields[i] = c;
        }
        return;
    }
    if (dst->kind == 2 && src->kind == 2) {
        int flex = dst->u.arr.dynamic && !dst->u.arr.is_view;
        if (!flex) {
            if (dst->u.arr.rank != src->u.arr.rank || dst->u.arr.nelems != src->u.arr.nelems) {
                rt(pos, "array shape does not match");
            }
            for (int i = 0; i < dst->u.arr.rank; i++) {
                if (dst->u.arr.dims[i] != src->u.arr.dims[i]) {
                    rt(pos, "array shape does not match");
                }
            }
        } else {
            for (int64_t i = 0; i < dst->u.arr.nelems; i++) {
                val_drop(dst->u.arr.elems[i]);
            }
            yfree(dst->u.arr.elems);
            dst->u.arr.elems = NULL;
            dst->u.arr.nelems = src->u.arr.nelems;
            dst->u.arr.rank = 1;
            dst->u.arr.dims[0] = src->u.arr.nelems > 2147483647 ? 2147483647 : (int32_t)src->u.arr.nelems;
            if (src->u.arr.nelems > 0) {
                dst->u.arr.elems = ymalloc((size_t)src->u.arr.nelems * sizeof(Val));
            }
        }
        for (int64_t i = 0; i < src->u.arr.nelems; i++) {
            Val c = deep_copy(e, src->u.arr.elems[i]);
            if (!flex) {
                val_drop(dst->u.arr.elems[i]);
            }
            dst->u.arr.elems[i] = c;
        }
        return;
    }
    rt(pos, "cannot copy this value");
}

static Obj *make_view(Exec *e, Obj *base, int64_t off, int rank, const int32_t *dims, Type *elem, int is_rect) {
    while (base->u.arr.is_view && base->u.arr.owner) {
        off += (int64_t)(base->u.arr.elems - base->u.arr.owner->u.arr.elems);
        base = base->u.arr.owner;
    }
    Obj *v = new_obj(e, 2);
    v->u.arr.elem = elem;
    v->u.arr.rank = rank;
    v->u.arr.is_rect = is_rect;
    v->u.arr.is_view = 1;
    v->u.arr.owner = base;
    obj_incref(base);
    v->u.arr.nelems = prod_dims(dims, rank);
    for (int i = 0; i < rank; i++) {
        v->u.arr.dims[i] = dims[i];
    }
    v->u.arr.elems = base->u.arr.elems + off;
    return v;
}

static Val *cell_of(Exec *e, Expr *x, int *through, int *is_const, Obj **view) {
    *through = 0;
    *is_const = 0;
    *view = NULL;
    if (!x) {
        return NULL;
    }
    if (x->kind == EX_NAME || x->kind == EX_THIS) {
        if (x->bare_field && e->fr && e->fr->fn && e->fr->fn->owner) {
            Val *th = &e->fr->slot[0];
            if (!e->fr->bound[0]) rt(x->pos, "unbound this");
            if (th->type && th->type->kind == TY_CLASS) {
                if (!th->u.cls || !th->u.cls->alive) rt(x->pos, "nil class");
                *is_const = x->lv_const;
                return &th->u.cls->fields[x->field_index];
            }
            if (th->u.obj) {
                *is_const = x->lv_const;
                return &th->u.obj->u.st.fields[x->field_index];
            }
        }
        if (x->is_local && e->fr) {
            if (!e->fr->bound[x->local_slot]) rt(x->pos, "unbound variable");
            Symbol *sy = e->fr->fn->locals[x->local_slot];
            *through = sy && sy->write_through;
            *is_const = sy && sy->is_const;
            return &e->fr->slot[x->local_slot];
        }
        if (x->is_global && x->sym) {
            if (!x->sym->bound) rt(x->pos, "unbound variable");
            *is_const = x->sym->is_const;
            *through = 0;
            return &x->sym->val;
        }
    }
    if (x->kind == EX_FIELD) {
        Val *base = cell_of(e, x->a, through, is_const, view);
        if (*view) {
            rt(x->pos, "field of a subarray");
        }
        if (!base || !base->type) rt(x->pos, "missing base");
        if (base->type->kind == TY_CLASS) {
            if (!base->u.cls || !base->u.cls->alive) rt(x->pos, "nil class");
            *through = 0;
            return &base->u.cls->fields[x->field_index];
        }
        if (base->type->kind == TY_STRUCT && base->u.obj) {
            *through = 0;
            return &base->u.obj->u.st.fields[x->field_index];
        }
        rt(x->pos, "value has no fields");
    }
    if (x->kind == EX_INDEX) {
        Val *base = cell_of(e, x->a, through, is_const, view);
        Obj *arr = NULL;
        if (*view) {
            arr = *view;
            *view = NULL;
        } else if (base && base->u.obj) {
            arr = base->u.obj;
        }
        if (!arr || arr->kind != 2) rt(x->pos, "index of a non-array");
        int32_t ix[8];
        for (int i = 0; i < x->nlist; i++) {
            Val iv = eval(e, x->list[i], NULL);
            ix[i] = as_i32(e, iv, x->pos);
            val_drop(iv);
        }
        if (x->nlist < arr->u.arr.rank) {
            int32_t dims[8];
            int left = arr->u.arr.rank - x->nlist;
            for (int i = 0; i < left; i++) dims[i] = arr->u.arr.dims[x->nlist + i];
            int64_t off = 0;
            int64_t stride = prod_dims(dims, left);
            for (int i = 0; i < x->nlist; i++) {
                int32_t k = norm_ix(ix[i], arr->u.arr.dims[i], x->pos);
                off += (int64_t)k * stride;
                if (i + 1 < x->nlist) {
                    /* stride already accounts for the tail; recompute per prefix is simpler via flat_of */
                }
            }
            off = flat_of(arr, ix, x->nlist, x->pos) * 0 + off;
            /* Recompute offset with flat_of which includes the tail stride. */
            off = 0;
            {
                int64_t st = prod_dims(arr->u.arr.dims + x->nlist, left);
                for (int i = x->nlist - 1; i >= 0; i--) {
                    int32_t k = norm_ix(ix[i], arr->u.arr.dims[i], x->pos);
                    off += (int64_t)k * st;
                    if (i > 0) st *= arr->u.arr.dims[i];
                }
            }
            *view = make_view(e, arr, off, left, dims, arr->u.arr.elem, left > 1);
            *through = 1;
            return NULL;
        }
        int64_t off = flat_of(arr, ix, x->nlist, x->pos);
        if (off < 0 || off >= arr->u.arr.nelems) rt(x->pos, "index out of range");
        *through = 0;
        return &arr->u.arr.elems[off];
    }
    return NULL;
}

static void store_place(Exec *e, Val *cell, Obj *view, int through, int is_const, Val rhs, SrcPos pos) {
    if (is_const) rt(pos, "cannot assign to const");
    if (view) {
        if (!rhs.u.obj) rt(pos, "missing value");
        copy_into(e, view, rhs.u.obj, pos);
        val_drop(rhs);
        obj_decref(view);
        return;
    }
    if (!cell) rt(pos, "cannot assign here");
    if (through && cell->type && type_is_composite(cell->type) && cell->u.obj && rhs.u.obj) {
        copy_into(e, cell->u.obj, rhs.u.obj, pos);
        val_drop(rhs);
        return;
    }
    if (rhs.type && type_is_composite(rhs.type) && !through) {
        Val d = deep_copy(e, rhs);
        val_drop(rhs);
        rhs = d;
    }
    val_drop(*cell);
    *cell = rhs;
}

static void mark_val(Val *v);

static void mark_obj(Obj *o) {
    if (!o || o->mark) return;
    o->mark = 1;
    if (o->kind == 2) {
        if (o->u.arr.is_view && o->u.arr.owner) mark_obj(o->u.arr.owner);
        if (!o->u.arr.is_view) {
            for (int64_t i = 0; i < o->u.arr.nelems; i++) mark_val(&o->u.arr.elems[i]);
        } else {
            for (int64_t i = 0; i < o->u.arr.nelems; i++) mark_val(&o->u.arr.elems[i]);
        }
    } else if (o->kind == 3) {
        for (int i = 0; i < o->u.st.n; i++) mark_val(&o->u.st.fields[i]);
    }
}

static void mark_val(Val *v) {
    if (!v || !v->type) return;
    if (v->type->kind == TY_CLASS && v->u.cls && v->u.cls->alive && !v->u.cls->mark) {
        v->u.cls->mark = 1;
        Type *t = v->u.cls->type;
        for (int i = 0; t && i < t->nfields; i++) mark_val(&v->u.cls->fields[i]);
    } else if ((v->type->kind == TY_ARRAY || v->type->kind == TY_STRUCT || v->type->kind == TY_STR) && v->u.obj) {
        mark_obj(v->u.obj);
    }
}

static void nil_refs(Exec *e, ClassObj *c) {
    for (ClassObj *o = e->classes; o; o = o->next) {
        if (!o->type) continue;
        for (int i = 0; i < o->type->nfields; i++) {
            Val *f = &o->fields[i];
            if (f->type && f->type->kind == TY_CLASS && f->u.cls == c) f->u.cls = NULL;
        }
    }
    for (Obj *o = e->objs; o; o = o->next) {
        if (o->kind == 2 && o->u.arr.elems && !o->u.arr.is_view) {
            for (int64_t i = 0; i < o->u.arr.nelems; i++) {
                if (o->u.arr.elems[i].type && o->u.arr.elems[i].type->kind == TY_CLASS && o->u.arr.elems[i].u.cls == c) {
                    o->u.arr.elems[i].u.cls = NULL;
                }
            }
        } else if (o->kind == 3) {
            for (int i = 0; i < o->u.st.n; i++) {
                if (o->u.st.fields[i].type && o->u.st.fields[i].type->kind == TY_CLASS && o->u.st.fields[i].u.cls == c) {
                    o->u.st.fields[i].u.cls = NULL;
                }
            }
        }
    }
    for (Frame *fr = e->fr; fr; fr = fr->up) {
        for (int i = 0; i < fr->n; i++) {
            if (fr->bound[i] && fr->slot[i].type && fr->slot[i].type->kind == TY_CLASS && fr->slot[i].u.cls == c) {
                fr->slot[i].u.cls = NULL;
            }
        }
    }
    if (e->pg) {
        for (int mi = 0; mi < e->pg->nmods; mi++) {
            Module *m = e->pg->mods[mi];
            for (int i = 0; i < m->nsyms; i++) {
                Symbol *sy = m->syms[i];
                if (sy->kind == SY_VAR && sy->bound && sy->val.type && sy->val.type->kind == TY_CLASS && sy->val.u.cls == c) {
                    sy->val.u.cls = NULL;
                }
            }
        }
    }
}

static void call_fn(Exec *e, FnSymbol *f, Val *args, int nargs, ClassObj *this_cls, Obj *this_obj, SrcPos pos);

static void gc(Exec *e) {
    if (e->gc_lock || e->inhibit_gc) return;
    e->gc_lock = 1;
    e->inhibit_gc = 1;
    for (ClassObj *c = e->classes; c; c = c->next) c->mark = 0;
    for (Obj *o = e->objs; o; o = o->next) o->mark = 0;
    for (Frame *fr = e->fr; fr; fr = fr->up) {
        for (int i = 0; i < fr->n; i++) if (fr->bound[i]) mark_val(&fr->slot[i]);
    }
    if (e->pg) {
        for (int mi = 0; mi < e->pg->nmods; mi++) {
            Module *m = e->pg->mods[mi];
            for (int i = 0; i < m->nsyms; i++) {
                Symbol *sy = m->syms[i];
                if (sy->kind == SY_VAR && sy->bound) mark_val(&sy->val);
            }
        }
    }
    for (int i = 0; i < e->nrets; i++) mark_val(&e->rets[i]);
    int nd = 0;
    for (ClassObj *c = e->classes; c; c = c->next) if (c->alive && !c->mark) nd++;
    if (nd) {
        ClassObj **dead = ymalloc((size_t)nd * sizeof *dead);
        int k = 0;
        for (ClassObj *c = e->classes; c; c = c->next) if (c->alive && !c->mark) dead[k++] = c;
        for (int i = 0; i < nd; i++) {
            for (int j = i + 1; j < nd; j++) {
                if (dead[j]->serial > dead[i]->serial) {
                    ClassObj *tmp = dead[i];
                    dead[i] = dead[j];
                    dead[j] = tmp;
                }
            }
        }
        for (volatile int i = 0; i < nd; i++) {
            ClassObj *c = dead[i];
            if (!c->alive) continue;
            if (c->type && c->type->dtor && !c->dtor_ran) {
                c->dtor_ran = 1;
                c->pinned = 1;
                jmp_buf *saved = NULL;
                (void)saved;
                jmp_buf jb;
                jmp_buf old;
                memcpy(&old, &e->jmp, sizeof old);
                int old_alive = e->alive_jmp;
                if (setjmp(jb) == 0) {
                    memcpy(&e->jmp, &jb, sizeof jb);
                    e->alive_jmp = 1;
                    call_fn(e, c->type->dtor, NULL, 0, c, NULL, c->type->dtor->pos);
                } else {
                    e->dtor_fail = 1;
                }
                memcpy(&e->jmp, &old, sizeof old);
                e->alive_jmp = old_alive;
                c->pinned = 0;
            }
            for (ClassObj *m = e->classes; m; m = m->next) m->mark = 0;
            for (Frame *fr = e->fr; fr; fr = fr->up)
                for (int si = 0; si < fr->n; si++)
                    if (fr->bound[si]) mark_val(&fr->slot[si]);
            if (e->pg) {
                for (int mi = 0; mi < e->pg->nmods; mi++) {
                    Module *m = e->pg->mods[mi];
                    for (int si = 0; si < m->nsyms; si++) {
                        Symbol *sy = m->syms[si];
                        if (sy->kind == SY_VAR && sy->bound) mark_val(&sy->val);
                    }
                }
            }
            if (c->mark) e->dtor_resurrect = 1;
            nil_refs(e, c);
            c->alive = 0;
        }
        for (int i = 0; i < nd; i++) {
            ClassObj *c = dead[i];
            if (!c->fields) continue;
            int nf = c->type ? c->type->nfields : 0;
            for (int f = 0; f < nf; f++) val_drop(c->fields[f]);
            yfree(c->fields);
            c->fields = NULL;
        }
        yfree(dead);
    }
    e->inhibit_gc = 0;
    e->gc_lock = 0;
    if (e->dtor_resurrect) {
        e->dtor_resurrect = 0;
        rt((SrcPos){0}, "destructor made this reachable");
    }
    if (e->dtor_fail) {
        e->dtor_fail = 0;
        rt((SrcPos){0}, "destructor failed");
    }
}

static void write_out(FILE *fp, Val v, SrcPos pos) {
    if (v.type && v.type->kind == TY_STR && v.u.obj) {
        char *s = NULL;
        size_t n = 0;
        if (u16_to_utf8(v.u.obj->u.str.u, v.u.obj->u.str.n, &s, &n) != 0) {
            rt(pos, "string is not valid Unicode");
        }
        fwrite(s, 1, n, fp);
        yfree(s);
        return;
    }
    if (v.type && v.type->kind == TY_I32) {
        char buf[80];
        if (intv_fmt(&v.u.i, buf, sizeof buf) < 0) rt(pos, "format failed");
        fputs(buf, fp);
        return;
    }
    rt(pos, "bad io argument");
}

static Val read_line(Exec *e, SrcPos pos) {
    char *buf = NULL;
    size_t n = 0, cap = 0;
    int c;
    int any = 0;
    while ((c = fgetc(stdin)) != EOF && c != '\n') {
        any = 1;
        if (n + 2 > cap) {
            cap = cap ? cap * 2 : 64;
            buf = yrealloc(buf, cap);
        }
        buf[n++] = (char)c;
    }
    if (n && buf[n - 1] == '\r') n--;
    /* TEMPORARY: at EOF, io.in returns "". The spec does not define this yet. */
    (void)any;
    (void)pos;
    uint16_t *u = NULL;
    int32_t un = 0;
    if (utf8_to_u16(buf ? buf : "", n, &u, &un) != 0) {
        yfree(buf);
        rt(pos, "stdin is not valid UTF-8");
    }
    yfree(buf);
    Val v = vnil();
    v.type = type_builtin(TY_STR);
    v.u.obj = make_str_units(e, u, un);
    yfree(u);
    return v;
}

static void builtin_call(Exec *e, FnSymbol *f, Val *args, Val *out) {
    SrcPos pos = f->pos;
    if (f->builtin == 1) {
        *out = read_line(e, pos);
        return;
    }
    if (f->builtin == 2 || f->builtin == 3) {
        write_out(stdout, args[0], pos);
        fflush(stdout);
        return;
    }
    if (f->builtin == 4 || f->builtin == 5) {
        write_out(stderr, args[0], pos);
        fflush(stderr);
        return;
    }
    rt(pos, "unknown builtin");
}

static void call_fn(Exec *e, FnSymbol *f, Val *args, int nargs, ClassObj *this_cls, Obj *this_obj, SrcPos pos) {
    if (!f) rt(pos, "nil function");
    if (f->builtin) {
        Val one = vnil();
        builtin_call(e, f, args, &one);
        if (f->nresults == 1) {
            e->rets[0] = one;
            e->nrets = 1;
        } else {
            val_drop(one);
            e->nrets = 0;
        }
        for (int i = 0; i < nargs; i++) val_drop(args[i]);
        return;
    }
    if (e->depth > 4096) rt(pos, "call stack exhausted");
    e->depth++;
    Frame fr;
    memset(&fr, 0, sizeof fr);
    fr.fn = f;
    fr.n = f->nlocals > 0 ? f->nlocals : 1;
    fr.slot = ymalloc((size_t)fr.n * sizeof(Val));
    fr.bound = ymalloc((size_t)fr.n);
    fr.up = e->fr;
    e->fr = &fr;
    int s = 0;
    if (f->is_method || f->is_dtor) {
        fr.slot[0].type = f->owner;
        if (this_cls) fr.slot[0].u.cls = this_cls;
        if (this_obj) {
            fr.slot[0].u.obj = this_obj;
            obj_incref(this_obj);
        }
        fr.bound[0] = 1;
        s = 1;
    }
    for (int i = 0; i < f->nparams && s < fr.n; i++, s++) {
        fr.slot[s] = args[i];
        fr.bound[s] = 1;
        args[i] = vnil();
    }
    e->flow = 0;
    e->nrets = 0;
    if (f->body) exec_stmt(e, f->body);
    int flow = e->flow;
    if (flow == 1) e->flow = 0;
    for (int i = 0; i < fr.n; i++) {
        if (fr.bound[i]) val_drop(fr.slot[i]);
    }
    yfree(fr.slot);
    yfree(fr.bound);
    e->fr = fr.up;
    e->depth--;
    if (flow == 2 || flow == 3) {
        /* break/continue do not escape a function */
    }
}

static Val num_bin(Exec *e, int op, Val L, Val R, Type *ty, SrcPos pos) {
    (void)e;
    Val o = vnil();
    o.type = ty;
    if (!ty) rt(pos, "bad operands");
    if (ty->kind == TY_STR && op == TK_PLUS) {
        Obj *a = L.u.obj;
        Obj *b = R.u.obj;
        int64_t n = (int64_t)a->u.str.n + b->u.str.n;
        if (n > 2147483647LL) rt(pos, "string is too long");
        uint16_t *u = ymalloc((size_t)(n + 1) * sizeof(uint16_t));
        if (a->u.str.n) memcpy(u, a->u.str.u, (size_t)a->u.str.n * sizeof(uint16_t));
        if (b->u.str.n) memcpy(u + a->u.str.n, b->u.str.u, (size_t)b->u.str.n * sizeof(uint16_t));
        u[n] = 0;
        o.type = type_builtin(TY_STR);
        o.u.obj = make_str_units(e, u, (int32_t)n);
        yfree(u);
        val_drop(L);
        val_drop(R);
        return o;
    }
    if (type_is_float(ty->kind)) {
        double a = L.type->kind == TY_F32 ? (double)L.u.f32 : (L.type && type_is_int(L.type->kind) ? 0 : L.u.f64);
        double b = R.type->kind == TY_F32 ? (double)R.u.f32 : R.u.f64;
        if (L.type && type_is_int(L.type->kind)) {
            double d = 0;
            if (!intv_to_f64_exact(&L.u.i, &d)) rt(pos, "int to float failed");
            a = d;
        } else if (L.type && L.type->kind == TY_F32) a = (double)L.u.f32;
        else a = L.u.f64;
        if (R.type && type_is_int(R.type->kind)) {
            double d = 0;
            if (!intv_to_f64_exact(&R.u.i, &d)) rt(pos, "int to float failed");
            b = d;
        } else if (R.type && R.type->kind == TY_F32) b = (double)R.u.f32;
        else b = R.u.f64;
        if (op == TK_SLASH && b == 0.0) rt(pos, "division by zero");
        double r = 0;
        if (op == TK_PLUS) r = a + b;
        else if (op == TK_MINUS) r = a - b;
        else if (op == TK_STAR) r = a * b;
        else if (op == TK_SLASH) r = a / b;
        else rt(pos, "bad float operator");
        if (!isfinite(r)) rt(pos, "float result is not finite");
        if (r == 0) r = 0;
        if (ty->kind == TY_F32) {
            float f = (float)r;
            if (!isfinite(f)) rt(pos, "float result is not finite");
            o.u.f32 = f == 0 ? 0 : f;
        } else o.u.f64 = r;
        return o;
    }
    Val Lc = convert_to(e, L, ty, NULL, 0, pos);
    Val Rc = convert_to(e, R, ty, NULL, 0, pos);
    IntV d;
    int ok = 0;
    if (op == TK_PLUS) ok = intv_add(&d, &Lc.u.i, &Rc.u.i);
    else if (op == TK_MINUS) ok = intv_sub(&d, &Lc.u.i, &Rc.u.i);
    else if (op == TK_STAR) ok = intv_mul(&d, &Lc.u.i, &Rc.u.i);
    else if (op == TK_SLASH) ok = intv_div(&d, &Lc.u.i, &Rc.u.i);
    else if (op == TK_PERCENT) ok = intv_mod(&d, &Lc.u.i, &Rc.u.i);
    else if (op == TK_SHL) ok = intv_shl(&d, &Lc.u.i, &Rc.u.i);
    else if (op == TK_SHR) ok = intv_shr(&d, &Lc.u.i, &Rc.u.i);
    else if (op == TK_AMP) { intv_and(&d, &Lc.u.i, &Rc.u.i); ok = 1; }
    else if (op == TK_PIPE) { intv_or(&d, &Lc.u.i, &Rc.u.i); ok = 1; }
    else if (op == TK_CARET) { intv_xor(&d, &Lc.u.i, &Rc.u.i); ok = 1; }
    else rt(pos, "bad operator");
    if (!ok) rt(pos, "integer operation failed");
    o.u.i = d;
    o.type = ty;
    return o;
}

static int cmp_str(Obj *a, Obj *b, SrcPos pos, int *eq_only) {
    (void)eq_only;
    int32_t i = 0, j = 0;
    while (i < a->u.str.n || j < b->u.str.n) {
        uint32_t ca = 0, cb = 0;
        int enda = i >= a->u.str.n;
        int endb = j >= b->u.str.n;
        if (!enda) {
            uint16_t u = a->u.str.u[i++];
            if (u >= 0xD800 && u <= 0xDBFF) {
                if (i >= a->u.str.n) rt(pos, "lone surrogate");
                uint16_t lo = a->u.str.u[i++];
                if (lo < 0xDC00 || lo > 0xDFFF) rt(pos, "lone surrogate");
                ca = 0x10000 + ((u - 0xD800) << 10) + (lo - 0xDC00);
            } else if (u >= 0xDC00 && u <= 0xDFFF) rt(pos, "lone surrogate");
            else ca = u;
        }
        if (!endb) {
            uint16_t u = b->u.str.u[j++];
            if (u >= 0xD800 && u <= 0xDBFF) {
                if (j >= b->u.str.n) rt(pos, "lone surrogate");
                uint16_t lo = b->u.str.u[j++];
                if (lo < 0xDC00 || lo > 0xDFFF) rt(pos, "lone surrogate");
                cb = 0x10000 + ((u - 0xD800) << 10) + (lo - 0xDC00);
            } else if (u >= 0xDC00 && u <= 0xDFFF) rt(pos, "lone surrogate");
            else cb = u;
        }
        if (enda && !endb) return -1;
        if (!enda && endb) return 1;
        if (ca < cb) return -1;
        if (ca > cb) return 1;
    }
    return 0;
}

static int values_equal(Exec *e, Val a, Val b, SrcPos pos, int depth);

static int values_equal(Exec *e, Val a, Val b, SrcPos pos, int depth) {
    if (depth > 64) return 1;
    if (!a.type || !b.type) return 0;
    if (a.type->kind == TY_STR && b.type->kind == TY_STR) {
        return cmp_str(a.u.obj, b.u.obj, pos, NULL) == 0;
    }
    if (type_is_int(a.type->kind) && type_is_int(b.type->kind) && a.type->kind == b.type->kind) {
        return intv_cmp(&a.u.i, &b.u.i) == 0;
    }
    if (a.type->kind == TY_F64 && b.type->kind == TY_F64) return a.u.f64 == b.u.f64;
    if (a.type->kind == TY_F32 && b.type->kind == TY_F32) return a.u.f32 == b.u.f32;
    if (a.type->kind == TY_BOOL) return a.u.b == b.u.b;
    if (a.type->kind == TY_CHAR) return a.u.ch == b.u.ch;
    if (a.type->kind == TY_FN) return a.u.fn == b.u.fn;
    if (a.type->kind == TY_CLASS && b.type->kind == TY_CLASS) {
        if (a.u.cls == NULL || b.u.cls == NULL) return a.u.cls == b.u.cls;
        if (a.u.cls == b.u.cls) return 1;
        if (a.type != b.type && !type_eq(a.type, b.type)) return 0;
        for (int i = 0; i < a.type->nfields; i++) {
            if (!values_equal(e, a.u.cls->fields[i], b.u.cls->fields[i], pos, depth + 1)) return 0;
        }
        return 1;
    }
    if (a.type->kind == TY_STRUCT && b.type->kind == TY_STRUCT && a.u.obj && b.u.obj) {
        if (a.u.obj->u.st.n != b.u.obj->u.st.n) return 0;
        for (int i = 0; i < a.u.obj->u.st.n; i++) {
            if (!values_equal(e, a.u.obj->u.st.fields[i], b.u.obj->u.st.fields[i], pos, depth + 1)) return 0;
        }
        return 1;
    }
    if (a.type->kind == TY_ARRAY && b.type->kind == TY_ARRAY && a.u.obj && b.u.obj) {
        Obj *A = a.u.obj;
        Obj *B = b.u.obj;
        if (A->u.arr.rank != B->u.arr.rank || A->u.arr.nelems != B->u.arr.nelems) return 0;
        for (int i = 0; i < A->u.arr.rank; i++) if (A->u.arr.dims[i] != B->u.arr.dims[i]) return 0;
        for (int64_t i = 0; i < A->u.arr.nelems; i++) {
            if (!values_equal(e, A->u.arr.elems[i], B->u.arr.elems[i], pos, depth + 1)) return 0;
        }
        return 1;
    }
    return 0;
}

static Val eval(Exec *e, Expr *x, Type *expect) {
    if (!x) return vnil();
    Val r = vnil();
    switch (x->kind) {
    case EX_INT: {
        IntV v;
        if (intv_parse_pref(&v, x->text ? x->text : "0", x->int_base ? x->int_base : 10) != 0) rt(x->pos, "bad integer");
        r.type = x->type ? x->type : type_builtin(TY_I32);
        if (x->type && type_is_int(x->type->kind)) {
            IntV c;
            if (!intv_convert(&c, &v, type_bits(x->type->kind), type_is_signed(x->type->kind))) rt(x->pos, "integer literal out of range");
            r.u.i = c;
        } else r.u.i = v;
        break;
    }
    case EX_FLOAT: {
        r.type = x->type ? x->type : type_builtin(TY_F64);
        if (r.type->kind == TY_F32) {
            float f = strtof(x->text ? x->text : "0", NULL);
            if (!isfinite(f)) rt(x->pos, "float is not finite");
            r.u.f32 = f == 0 ? 0 : f;
        } else {
            double d = strtod(x->text ? x->text : "0", NULL);
            if (!isfinite(d)) rt(x->pos, "float is not finite");
            r.u.f64 = d == 0 ? 0 : d;
        }
        break;
    }
    case EX_BOOL:
        r.type = type_builtin(TY_BOOL);
        r.u.b = x->bool_val;
        break;
    case EX_CHAR:
        r.type = type_builtin(TY_CHAR);
        r.u.ch = x->char_val;
        break;
    case EX_STR: {
        uint16_t *u = NULL;
        int32_t n = 0;
        if (utf8_to_u16(x->text ? x->text : "", x->text_len, &u, &n) != 0) rt(x->pos, "string is not valid Unicode");
        r.type = type_builtin(TY_STR);
        r.u.obj = make_str_units(e, u, n);
        yfree(u);
        break;
    }
    case EX_NIL:
        r.type = x->type;
        break;
    case EX_THIS:
    case EX_NAME: {
        int th = 0, cst = 0;
        Obj *view = NULL;
        Val *cell = cell_of(e, x, &th, &cst, &view);
        if (view) {
            r.type = x->type;
            r.u.obj = view;
            break;
        }
        if (!cell) rt(x->pos, "cannot read this value");
        r = val_clone(*cell);
        break;
    }
    case EX_DOLLAR: {
        int in_fn = e->fr && e->fr->fn && !e->fr->fn->is_dtor;
        /* Param defaults and top-level use script dollars. A normal call has a frame. */
        if (!e->fr) {
            if (x->dollar_count) {
                r.type = type_builtin(TY_I32);
                intv_from_i64(&r.u.i, e->nsargs, 32, 1);
            } else if (x->dollar_u == 0 && !x->dollar_big) {
                const char *p = e->pg && e->pg->entry_abs ? e->pg->entry_abs : "";
                uint16_t *u = NULL;
                int32_t n = 0;
                utf8_to_u16(p, strlen(p), &u, &n);
                r.type = type_builtin(TY_STR);
                r.u.obj = make_str_units(e, u, n);
                yfree(u);
            } else {
                r.type = type_builtin(TY_STR);
                const char *s = "";
                if (!x->dollar_big && x->dollar_u >= 1 && (int)x->dollar_u <= e->nsargs) s = e->sargs[x->dollar_u - 1];
                uint16_t *u = NULL;
                int32_t n = 0;
                utf8_to_u16(s, strlen(s), &u, &n);
                r.u.obj = make_str_units(e, u, n);
                yfree(u);
            }
            break;
        }
        if (x->dollar_count) {
            r.type = type_builtin(TY_I32);
            int np = e->fr->fn->nparams;
            intv_from_i64(&r.u.i, np, 32, 1);
            break;
        }
        if (x->dollar_u == 0) {
            const char *nm = e->fr->fn->name ? e->fr->fn->name : "";
            uint16_t *u = NULL;
            int32_t n = 0;
            utf8_to_u16(nm, strlen(nm), &u, &n);
            r.type = type_builtin(TY_STR);
            r.u.obj = make_str_units(e, u, n);
            yfree(u);
            break;
        }
        int idx = (int)x->dollar_u;
        int base = (e->fr->fn->is_method || e->fr->fn->is_dtor) ? 1 : 0;
        Val *cell = &e->fr->slot[base + idx - 1];
        r = val_clone(*cell);
        (void)in_fn;
        break;
    }
    case EX_UNARY: {
        Val a = eval(e, x->a, NULL);
        if (x->op == TK_BANG) {
            r.type = type_builtin(TY_BOOL);
            r.u.b = !truth(a, x->pos);
            val_drop(a);
            break;
        }
        if (x->op == TK_TILDE) {
            r.type = a.type;
            intv_not(&r.u.i, &a.u.i);
            break;
        }
        if (type_is_float(a.type->kind)) {
            double d = a.type->kind == TY_F32 ? (double)a.u.f32 : a.u.f64;
            if (x->op == TK_MINUS) d = -d;
            if (!isfinite(d)) rt(x->pos, "float result is not finite");
            if (d == 0) d = 0;
            r.type = a.type;
            if (a.type->kind == TY_F32) r.u.f32 = (float)d;
            else r.u.f64 = d;
            break;
        }
        r.type = a.type;
        if (x->op == TK_MINUS) {
            if (!intv_neg(&r.u.i, &a.u.i)) rt(x->pos, "negation out of range");
        } else r.u.i = a.u.i;
        break;
    }
    case EX_BINARY: {
        if (x->op == TK_AND || x->op == TK_OR) {
            Val L = eval(e, x->a, NULL);
            int lb = truth(L, x->pos);
            val_drop(L);
            r.type = type_builtin(TY_BOOL);
            if (x->op == TK_AND && !lb) { r.u.b = false; break; }
            if (x->op == TK_OR && lb) { r.u.b = true; break; }
            Val R = eval(e, x->b, NULL);
            r.u.b = truth(R, x->pos);
            val_drop(R);
            break;
        }
        Val L = eval(e, x->a, NULL);
        Val R = eval(e, x->b, NULL);
        if (x->op == TK_EQEQ || x->op == TK_NE) {
            int eq = 0;
            if ((L.type && (L.type->kind == TY_CLASS || L.type->kind == TY_FN) && x->b && x->b->kind == EX_NIL) ||
                (R.type && (R.type->kind == TY_CLASS || R.type->kind == TY_FN) && x->a && x->a->kind == EX_NIL)) {
                if (L.type && L.type->kind == TY_CLASS) eq = L.u.cls == NULL;
                else if (R.type && R.type->kind == TY_CLASS) eq = R.u.cls == NULL;
                else if (L.type && L.type->kind == TY_FN) eq = L.u.fn == NULL;
                else eq = R.u.fn == NULL;
            } else if (L.type && R.type && type_is_numeric(L.type->kind) && type_is_numeric(R.type->kind) &&
                       !(L.type->kind == R.type->kind)) {
                Type *ty = x->cast_to ? x->cast_to : L.type;
                Val Lc = convert_to(e, L, ty, NULL, 0, x->pos);
                Val Rc = convert_to(e, R, ty, NULL, 0, x->pos);
                if (type_is_float(ty->kind)) {
                    double a = ty->kind == TY_F32 ? Lc.u.f32 : Lc.u.f64;
                    double b = ty->kind == TY_F32 ? Rc.u.f32 : Rc.u.f64;
                    eq = a == b;
                } else eq = intv_cmp(&Lc.u.i, &Rc.u.i) == 0;
            } else {
                eq = values_equal(e, L, R, x->pos, 0);
            }
            r.type = type_builtin(TY_BOOL);
            r.u.b = x->op == TK_NE ? !eq : eq;
            val_drop(L);
            val_drop(R);
            break;
        }
        if (x->op == TK_LT || x->op == TK_GT || x->op == TK_LE || x->op == TK_GE) {
            int c = 0;
            if (L.type && L.type->kind == TY_STR) {
                c = cmp_str(L.u.obj, R.u.obj, x->pos, NULL);
            } else if (L.type && L.type->kind == TY_CHAR) {
                if (L.u.ch < 0 || R.u.ch < 0) rt(x->pos, "ordering of the empty character is not specified");
                c = (L.u.ch > R.u.ch) - (L.u.ch < R.u.ch);
            } else {
                Type *ty = x->cast_to ? x->cast_to : L.type;
                Val Lc = convert_to(e, val_clone(L), ty, NULL, 0, x->pos);
                Val Rc = convert_to(e, val_clone(R), ty, NULL, 0, x->pos);
                if (ty && type_is_float(ty->kind)) {
                    double a = ty->kind == TY_F32 ? Lc.u.f32 : Lc.u.f64;
                    double b = ty->kind == TY_F32 ? Rc.u.f32 : Rc.u.f64;
                    c = (a > b) - (a < b);
                } else c = intv_cmp(&Lc.u.i, &Rc.u.i);
                val_drop(Lc);
                val_drop(Rc);
            }
            int bit = 0;
            if (x->op == TK_LT) bit = c < 0;
            else if (x->op == TK_GT) bit = c > 0;
            else if (x->op == TK_LE) bit = c <= 0;
            else bit = c >= 0;
            r.type = type_builtin(TY_BOOL);
            r.u.b = bit;
            val_drop(L);
            val_drop(R);
            break;
        }
        r = num_bin(e, x->op, L, R, x->type, x->pos);
        break;
    }
    case EX_TERNARY: {
        Val c = eval(e, x->a, NULL);
        int b = truth(c, x->pos);
        val_drop(c);
        r = eval(e, b ? x->b : x->c, NULL);
        if (x->type && r.type && !type_eq(r.type, x->type)) {
            r = convert_to(e, r, x->type, NULL, 0, x->pos);
        }
        break;
    }
    case EX_FIELD: {
        if (x->a && x->a->kind == EX_INDEX && x->a->dim_query && x->text && strcmp(x->text, "len") == 0) {
            int th, cst;
            Obj *view = NULL;
            Val *base = cell_of(e, x->a->a, &th, &cst, &view);
            Obj *arr = view ? view : (base ? base->u.obj : NULL);
            if (!arr) rt(x->pos, "len of a non-array");
            int dim = x->a->dim_commas;
            if (dim < 0 || dim >= arr->u.arr.rank) rt(x->pos, "no such dimension");
            r.type = type_builtin(TY_I32);
            intv_from_i64(&r.u.i, arr->u.arr.dims[dim], 32, 1);
            if (view) obj_decref(view);
            break;
        }
        if (x->text && strcmp(x->text, "len") == 0) {
            Val b = eval(e, x->a, NULL);
            if (b.type && b.type->kind == TY_STR && b.u.obj) {
                r.type = type_builtin(TY_I32);
                intv_from_i64(&r.u.i, b.u.obj->u.str.n, 32, 1);
            } else if (b.type && b.type->kind == TY_ARRAY && b.u.obj) {
                if (b.u.obj->u.arr.is_rect || (b.type->is_rect)) {
                    r.type = type_builtin(TY_U64);
                    intv_from_u64(&r.u.i, (uint64_t)b.u.obj->u.arr.nelems, 64, 0);
                } else {
                    r.type = type_builtin(TY_I32);
                    int64_t n = b.u.obj->u.arr.dynamic ? b.u.obj->u.arr.nelems : b.u.obj->u.arr.dims[0];
                    intv_from_i64(&r.u.i, n, 32, 1);
                }
            } else rt(x->pos, "len is not available");
            val_drop(b);
            break;
        }
        int th, cst;
        Obj *view = NULL;
        Val *cell = cell_of(e, x, &th, &cst, &view);
        if (view) {
            r.type = x->type;
            r.u.obj = view;
            break;
        }
        if (!cell) rt(x->pos, "cannot read field");
        r = val_clone(*cell);
        break;
    }
    case EX_INDEX: {
        int th, cst;
        Obj *view = NULL;
        Val *cell = cell_of(e, x, &th, &cst, &view);
        if (view) {
            r.type = x->type ? x->type : type_builtin(TY_I32);
            r.u.obj = view;
            if (x->type) r.type = x->type;
            break;
        }
        if (!cell) rt(x->pos, "cannot index");
        r = val_clone(*cell);
        break;
    }
    case EX_ARRAY: {
        Type *ty = x->type;
        Type *elem = ty && ty->kind == TY_ARRAY ? ty->elem : NULL;
        int32_t n = x->nlist;
        int32_t dims[1] = {n > 0 ? n : 0};
        int dynamic = !ty || ty->dynamic || n == 0;
        Obj *o = make_array(e, elem, 1, dynamic ? NULL : dims, dynamic, 0);
        if (dynamic && n > 0) {
            o->u.arr.elems = ymalloc((size_t)n * sizeof(Val));
            o->u.arr.nelems = n;
            o->u.arr.dims[0] = n;
        }
        for (int i = 0; i < x->nlist; i++) {
            Val el = eval(e, x->list[i], elem);
            if (elem) el = convert_to(e, el, elem, x->list[i]->chain, x->list[i]->nchain, x->pos);
            if (dynamic) o->u.arr.elems[i] = el;
            else {
                val_drop(o->u.arr.elems[i]);
                o->u.arr.elems[i] = el;
            }
        }
        r.type = ty ? ty : o->u.arr.elem;
        if (!ty) {
            Type *t = type_new(NULL, TY_ARRAY);
            t->elem = elem;
            t->dynamic = 1;
            t->rank = 1;
            r.type = t;
        }
        r.u.obj = o;
        break;
    }
    case EX_STRUCT: {
        Type *ty = x->type;
        if (!ty) rt(x->pos, "struct literal");
        Obj *o = make_struct(e, ty);
        for (int i = 0; i < x->ninits; i++) {
            int fi = -1;
            for (int f = 0; f < ty->nfields; f++) if (strcmp(ty->fields[f].name, x->init_names[i]) == 0) fi = f;
            if (fi < 0) rt(x->pos, "unknown field");
            Val v = eval(e, x->init_exprs[i], ty->fields[fi].type);
            v = convert_to(e, v, ty->fields[fi].type, NULL, 0, x->pos);
            if (type_is_composite(ty->fields[fi].type)) {
                Val d = deep_copy(e, v);
                val_drop(v);
                v = d;
            }
            val_drop(o->u.st.fields[fi]);
            o->u.st.fields[fi] = v;
        }
        r.type = ty;
        r.u.obj = o;
        break;
    }
    case EX_NEW: {
        Type *ty = x->type;
        if (!ty || ty->kind != TY_CLASS) rt(x->pos, "new needs a class");
        ClassObj *c = ymalloc(sizeof *c);
        c->type = ty;
        c->alive = 1;
        c->serial = ++e->serial;
        c->fields = ymalloc((size_t)(ty->nfields ? ty->nfields : 1) * sizeof(Val));
        c->next = e->classes;
        e->classes = c;
        for (int i = 0; i < ty->nfields; i++) c->fields[i] = default_val(e, ty->fields[i].type);
        for (int i = 0; i < x->ninits; i++) {
            int fi = -1;
            for (int f = 0; f < ty->nfields; f++) if (strcmp(ty->fields[f].name, x->init_names[i]) == 0) fi = f;
            if (fi < 0) rt(x->pos, "unknown field");
            Val v = eval(e, x->init_exprs[i], ty->fields[fi].type);
            v = convert_to(e, v, ty->fields[fi].type, NULL, 0, x->pos);
            if (type_is_composite(ty->fields[fi].type)) {
                Val d = deep_copy(e, v);
                val_drop(v);
                v = d;
            }
            val_drop(c->fields[fi]);
            c->fields[fi] = v;
        }
        r.type = ty;
        r.u.cls = c;
        break;
    }
    case EX_SIZEOF: {
        uint64_t sz = 0;
        if (!x->cast_to || !type_sizeof(x->cast_to, &sz)) rt(x->pos, "sizeof failed");
        r.type = type_builtin(TY_U64);
        intv_from_u64(&r.u.i, sz, 64, 0);
        break;
    }
    case EX_CAST: {
        Val a = eval(e, x->a, NULL);
        r = convert_to(e, a, x->cast_to, NULL, 0, x->pos);
        break;
    }
    case EX_CALL: {
        if (x->field_index == -3 || x->field_index == -4) {
            int th, cst;
            Obj *view = NULL;
            Val *cell = cell_of(e, x->a->a, &th, &cst, &view);
            Obj *arr = view ? view : (cell ? cell->u.obj : NULL);
            if (!arr || !arr->u.arr.dynamic || arr->u.arr.is_view) rt(x->pos, "append needs a dynamic array");
            if (x->field_index == -4) {
                if (arr->u.arr.nelems <= 0) rt(x->pos, "pop of an empty array");
                int64_t last = arr->u.arr.nelems - 1;
                r = arr->u.arr.elems[last];
                arr->u.arr.elems[last] = vnil();
                arr->u.arr.nelems--;
                arr->u.arr.dims[0] = (int32_t)arr->u.arr.nelems;
            } else {
                Val v = eval(e, x->args[0], arr->u.arr.elem);
                v = convert_to(e, v, arr->u.arr.elem, NULL, 0, x->pos);
                if (type_is_composite(arr->u.arr.elem)) {
                    Val d = deep_copy(e, v);
                    val_drop(v);
                    v = d;
                }
                arr->u.arr.elems = yrealloc(arr->u.arr.elems, (size_t)(arr->u.arr.nelems + 1) * sizeof(Val));
                arr->u.arr.elems[arr->u.arr.nelems++] = v;
                arr->u.arr.dims[0] = (int32_t)arr->u.arr.nelems;
            }
            if (view) obj_decref(view);
            break;
        }
        FnSymbol *f = x->fn;
        if (!f && x->a && x->a->kind != EX_FIELD) {
            Val fv = eval(e, x->a, NULL);
            if (!fv.u.fn) rt(x->pos, "call of nil function");
            f = fv.u.fn;
            val_drop(fv);
        }
        if (!f) rt(x->pos, "no function");
        int nargs = x->nargs;
        if (nargs < f->nrequired) {
            /* defaults filled below */
        }
        Val args[16];
        memset(args, 0, sizeof args);
        int total = f->nparams;
        if (total > 16) rt(x->pos, "too many parameters");
        for (int i = 0; i < total; i++) {
            if (i < nargs) {
                Expr *arg = x->args[i];
                int star = x->stars && x->stars[i];
                if (arg && arg->kind == EX_STAR) {
                    star = 1;
                    arg = arg->a;
                }
                int composite = type_is_composite(f->params[i].type);
                if (composite && star) {
                    Val v = eval(e, arg, NULL);
                    Val d = deep_copy(e, v);
                    val_drop(v);
                    args[i] = d;
                } else if (composite) {
                    int th, cst;
                    Obj *view = NULL;
                    int is_lv = arg && (arg->is_lvalue || arg->kind == EX_INDEX || arg->kind == EX_FIELD || arg->kind == EX_NAME || arg->kind == EX_THIS);
                    if (is_lv && arg->kind != EX_STRUCT && arg->kind != EX_ARRAY && arg->kind != EX_CALL && arg->kind != EX_CAST) {
                        Val *cell = cell_of(e, arg, &th, &cst, &view);
                        if (view) {
                            args[i].type = arg->type ? arg->type : f->params[i].type;
                            args[i].u.obj = view;
                        } else if (cell) {
                            args[i] = val_clone(*cell);
                        } else rt(x->pos, "bad argument");
                    } else {
                        args[i] = eval(e, arg, f->params[i].type);
                    }
                    if (arg && arg->nchain > 0) {
                        args[i] = convert_to(e, args[i], f->params[i].type, arg->chain, arg->nchain, x->pos);
                    }
                } else {
                    Val v = eval(e, arg, f->params[i].type);
                    args[i] = convert_to(e, v, f->params[i].type, arg ? arg->chain : NULL, arg ? arg->nchain : 0, x->pos);
                }
            } else if (f->params[i].def_expr) {
                Frame *saved = e->fr;
                e->fr = NULL;
                args[i] = eval(e, f->params[i].def_expr, f->params[i].type);
                e->fr = saved;
                args[i] = convert_to(e, args[i], f->params[i].type, NULL, 0, x->pos);
            }
        }
        ClassObj *recv_c = NULL;
        Obj *recv_o = NULL;
        if (f->is_method) {
            Expr *recv = (x->a && x->a->kind == EX_FIELD) ? x->a->a : NULL;
            if (!recv && e->fr) {
                recv_c = e->fr->slot[0].u.cls;
                recv_o = e->fr->slot[0].u.obj;
            } else if (recv) {
                if (f->owner && f->owner->kind == TY_CLASS) {
                    Val v = eval(e, recv, NULL);
                    if (!v.u.cls || !v.u.cls->alive) rt(x->pos, "nil class");
                    recv_c = v.u.cls;
                    val_drop(v);
                } else {
                    int th, cst;
                    Obj *view = NULL;
                    Val *cell = cell_of(e, recv, &th, &cst, &view);
                    if (view) rt(x->pos, "bad receiver");
                    if (!cell || !cell->u.obj) rt(x->pos, "bad receiver");
                    recv_o = cell->u.obj;
                }
            }
        }
        int nret_before = e->nrets;
        (void)nret_before;
        call_fn(e, f, args, total, recv_c, recv_o, x->pos);
        if (f->nresults == 1) {
            r = e->rets[0];
            e->nrets = 0;
        } else if (f->nresults > 1) {
            r = e->rets[0];
            /* multi kept in e->rets for the statement */
        }
        break;
    }
    default:
        rt(x->pos, "expression not executed");
    }
    (void)expect;
    return r;
}

static void exec_stmt(Exec *e, Stmt *st) {
    if (!st || e->flow) return;
    switch (st->kind) {
    case ST_EMPTY:
    case ST_FN:
    case ST_STRUCT:
    case ST_CLASS:
    case ST_USING:
    case ST_EXTERN:
    case ST_FIELD:
    case ST_DTOR:
        return;
    case ST_BLOCK:
        for (int i = 0; i < st->nbody && !e->flow; i++) exec_stmt(e, st->body[i]);
        return;
    case ST_VAR: {
        Val init = st->init ? eval(e, st->init, st->type) : default_val(e, st->type);
        if (st->type) init = convert_to(e, init, st->type, st->init ? st->init->chain : NULL, st->init ? st->init->nchain : 0, st->pos);
        if (init.type && type_is_composite(init.type)) {
            Val d = deep_copy(e, init);
            val_drop(init);
            init = d;
        }
        init.type = st->type ? st->type : init.type;
        if (e->fr && st->local_slot >= 0) {
            if (e->fr->bound[st->local_slot]) val_drop(e->fr->slot[st->local_slot]);
            e->fr->slot[st->local_slot] = init;
            e->fr->bound[st->local_slot] = 1;
        } else if (st->sym) {
            if (st->sym->bound) val_drop(st->sym->val);
            st->sym->val = init;
            st->sym->bound = 1;
        } else val_drop(init);
        gc(e);
        return;
    }
    case ST_EXPR:
        if (st->init) {
            if (st->init->kind == EX_CALL && st->init->fn && st->init->fn->nresults > 1) {
                Val v = eval(e, st->init, NULL);
                val_drop(v);
                for (int i = 0; i < e->nrets; i++) val_drop(e->rets[i]);
                e->nrets = 0;
            } else {
                Val v = eval(e, st->init, NULL);
                val_drop(v);
            }
        }
        gc(e);
        return;
    case ST_ASSIGN: {
        Val rhs[8];
        int nr = 0;
        if (st->nrhs == 1 && st->rhs[0] && st->rhs[0]->kind == EX_CALL && st->rhs[0]->fn && st->rhs[0]->fn->nresults == st->nlhs && st->nlhs > 1) {
            eval(e, st->rhs[0], NULL);
            nr = e->nrets;
            for (int i = 0; i < nr && i < 8; i++) rhs[i] = e->rets[i];
            e->nrets = 0;
        } else if (st->aop && st->nlhs == 1) {
            int th, cst;
            Obj *view = NULL;
            Val *cell = cell_of(e, st->lhs[0], &th, &cst, &view);
            Val cur = view ? (Val){0} : val_clone(*cell);
            if (view) {
                cur.type = st->lhs[0]->type;
                cur.u.obj = view;
                obj_incref(view);
            }
            Val rv = eval(e, st->rhs[0], NULL);
            Val combined = num_bin(e, st->aop, cur, rv, cell && cell->type ? cell->type : st->lhs[0]->type, st->pos);
            store_place(e, cell, view, th, cst, combined, st->pos);
            gc(e);
            return;
        } else {
            for (int i = 0; i < st->nrhs && i < 8; i++) rhs[nr++] = eval(e, st->rhs[i], NULL);
        }
        Val *cells[8];
        Obj *views[8];
        int ths[8], csts[8];
        for (int i = 0; i < st->nlhs && i < 8; i++) {
            Expr *lhs = st->lhs[i];
            views[i] = NULL;
            cells[i] = NULL;
            ths[i] = 0;
            csts[i] = 0;
            if (lhs && lhs->kind == EX_NAME && lhs->text && strcmp(lhs->text, "_") == 0 && lhs->nqname <= 1) {
                continue;
            }
            cells[i] = cell_of(e, lhs, &ths[i], &csts[i], &views[i]);
        }
        for (int i = 0; i < st->nlhs && i < nr && i < 8; i++) {
            store_place(e, cells[i], views[i], ths[i], csts[i], rhs[i], st->pos);
            rhs[i] = vnil();
        }
        if (e->fr) {
            for (int i = 0; i < st->nlhs; i++) {
                if (st->lhs[i] && st->lhs[i]->is_local) e->fr->bound[st->lhs[i]->local_slot] = 1;
            }
        }
        if (st->lhs[0] && st->lhs[0]->is_global && st->lhs[0]->sym) st->lhs[0]->sym->bound = 1;
        gc(e);
        return;
    }
    case ST_IF: {
        Val c = eval(e, st->cond, NULL);
        int b = truth(c, st->pos);
        val_drop(c);
        if (b) exec_stmt(e, st->then_br);
        else if (st->else_br) exec_stmt(e, st->else_br);
        gc(e);
        return;
    }
    case ST_WHILE: {
        while (!e->flow) {
            Val c = eval(e, st->cond, NULL);
            int b = truth(c, st->pos);
            val_drop(c);
            if (!b) break;
            exec_stmt(e, st->then_br);
            if (e->flow == 2) { e->flow = 0; break; }
            if (e->flow == 3) { e->flow = 0; continue; }
        }
        gc(e);
        return;
    }
    case ST_FOR: {
        if (st->for_in) {
            int th, cst;
            Obj *view = NULL;
            Val *cell = NULL;
            Val owned = vnil();
            Obj *arr = NULL;
            if (st->for_iter && (st->for_iter->is_lvalue || st->for_iter->kind == EX_NAME)) {
                cell = cell_of(e, st->for_iter, &th, &cst, &view);
                arr = view ? view : (cell ? cell->u.obj : NULL);
            }
            if (!arr && st->for_iter && st->for_iter->type && st->for_iter->type->kind == TY_STR) {
                owned = eval(e, st->for_iter, NULL);
            } else if (!arr) {
                owned = eval(e, st->for_iter, NULL);
                arr = owned.u.obj;
            }
            if (st->for_iter && st->for_iter->type && st->for_iter->type->kind == TY_STR) {
                if (!owned.u.obj) owned = eval(e, st->for_iter, NULL);
                Obj *s = owned.u.obj;
                int32_t i = 0;
                int32_t chv = 0;
                int have = 0;
                while (i < s->u.str.n && !e->flow) {
                    uint16_t u = s->u.str.u[i++];
                    uint32_t cp;
                    if (u >= 0xD800 && u <= 0xDBFF) {
                        if (i >= s->u.str.n) rt(st->pos, "lone surrogate");
                        uint16_t lo = s->u.str.u[i++];
                        if (lo < 0xDC00 || lo > 0xDFFF) rt(st->pos, "lone surrogate");
                        cp = 0x10000 + ((u - 0xD800) << 10) + (lo - 0xDC00);
                    } else if (u >= 0xDC00 && u <= 0xDFFF) rt(st->pos, "lone surrogate");
                    else cp = u;
                    if (!st->for_in_discard) {
                        Val cv = vnil();
                        cv.type = type_builtin(TY_CHAR);
                        cv.u.ch = (int32_t)cp;
                        if (st->for_slot >= 0 && e->fr) {
                            if (e->fr->bound[st->for_slot]) val_drop(e->fr->slot[st->for_slot]);
                            e->fr->slot[st->for_slot] = cv;
                            e->fr->bound[st->for_slot] = 1;
                        } else if (st->sym) {
                            if (st->sym->bound) val_drop(st->sym->val);
                            st->sym->val = cv;
                            st->sym->bound = 1;
                        }
                    }
                    have = 1;
                    chv = (int32_t)cp;
                    (void)chv;
                    (void)have;
                    exec_stmt(e, st->then_br);
                    if (e->flow == 2) { e->flow = 0; break; }
                    if (e->flow == 3) e->flow = 0;
                }
                val_drop(owned);
                gc(e);
                return;
            }
            if (!arr) rt(st->pos, "for-in needs an array");
            int64_t n = arr->u.arr.nelems;
            for (int64_t i = 0; i < n && !e->flow; i++) {
                if (i >= arr->u.arr.nelems) rt(st->pos, "index out of range");
                if (!st->for_in_discard) {
                    Val el = val_clone(arr->u.arr.elems[i]);
                    if (el.type && type_is_composite(el.type)) {
                        Val d = deep_copy(e, el);
                        val_drop(el);
                        el = d;
                    }
                    if (st->for_slot >= 0 && e->fr) {
                        if (e->fr->bound[st->for_slot]) val_drop(e->fr->slot[st->for_slot]);
                        e->fr->slot[st->for_slot] = el;
                        e->fr->bound[st->for_slot] = 1;
                    } else if (st->sym) {
                        if (st->sym->bound) val_drop(st->sym->val);
                        st->sym->val = el;
                        st->sym->bound = 1;
                    } else {
                        val_drop(el);
                    }
                }
                exec_stmt(e, st->then_br);
                if (e->flow == 2) { e->flow = 0; break; }
                if (e->flow == 3) e->flow = 0;
            }
            if (view) obj_decref(view);
            val_drop(owned);
            gc(e);
            return;
        }
        if (st->for_init) exec_stmt(e, st->for_init);
        while (!e->flow) {
            if (st->for_cond) {
                Val c = eval(e, st->for_cond, NULL);
                int b = truth(c, st->pos);
                val_drop(c);
                if (!b) break;
            }
            exec_stmt(e, st->then_br);
            if (e->flow == 2) { e->flow = 0; break; }
            if (e->flow == 1) break;
            if (e->flow == 3) e->flow = 0;
            if (st->for_step) exec_stmt(e, st->for_step);
        }
        gc(e);
        return;
    }
    case ST_SWITCH: {
        Val v = eval(e, st->sw_expr, NULL);
        int matched = 0;
        int def = -1;
        for (int i = 0; i < st->ncases; i++) {
            if (st->cases[i].is_default) { def = i; continue; }
            for (int k = 0; k < st->cases[i].nvals; k++) {
                Val cv = eval(e, st->cases[i].vals[k], NULL);
                int eq = values_equal(e, v, cv, st->pos, 0);
                if (!eq && v.type && cv.type && type_is_numeric(v.type->kind)) {
                    eq = intv_cmp(&v.u.i, &cv.u.i) == 0;
                }
                val_drop(cv);
                if (eq) { matched = 1; 
                    for (int b = 0; b < st->cases[i].nbody && !e->flow; b++) exec_stmt(e, st->cases[i].body[b]);
                    break;
                }
            }
            if (matched) break;
        }
        if (!matched && def >= 0) {
            for (int b = 0; b < st->cases[def].nbody && !e->flow; b++) exec_stmt(e, st->cases[def].body[b]);
        }
        val_drop(v);
        gc(e);
        return;
    }
    case ST_RETURN: {
        e->nrets = st->nrets;
        for (int i = 0; i < st->nrets && i < 8; i++) {
            Val v = eval(e, st->rets[i], NULL);
            if (e->fr && e->fr->fn && i < e->fr->fn->nresults) {
                v = convert_to(e, v, e->fr->fn->results[i], NULL, 0, st->pos);
            }
            if (v.type && type_is_composite(v.type)) {
                Val d = deep_copy(e, v);
                val_drop(v);
                v = d;
            }
            e->rets[i] = v;
        }
        e->flow = 1;
        return;
    }
    case ST_BREAK:
        e->flow = 2;
        return;
    case ST_CONTINUE:
        e->flow = 3;
        return;
    case ST_IMPORT:
        if (st->imp_mod && !st->imp_mod->exec_done) {
            st->imp_mod->exec_done = 1;
            for (int i = 0; i < st->imp_mod->nstmts; i++) exec_stmt(e, st->imp_mod->stmts[i]);
        }
        return;
    default:
        return;
    }
}

static void run_module(Exec *e, Module *m) {
    if (!m || m->exec_done) return;
    m->exec_done = 1;
    for (int i = 0; i < m->nstmts; i++) exec_stmt(e, m->stmts[i]);
}

int yy_exec(Prog *pg, char **args, int nargs) {
    Exec ex;
    memset(&ex, 0, sizeof ex);
    ex.pg = pg;
    ex.sargs = args;
    ex.nsargs = nargs;
    g_ex = &ex;
    if (setjmp(ex.jmp) != 0) {
        g_ex = NULL;
        return 1;
    }
    ex.alive_jmp = 1;
    if (pg->entry) run_module(&ex, pg->entry);
    g_ex = NULL;
    return 0;
}
