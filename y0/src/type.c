#include "type.h"

#include <string.h>

static Type g_bi[TY_MODULE + 1];
static int g_bi_ready;

static void fill_bi(TypeKind k, const char *name) {
    Type *t = &g_bi[k];
    memset(t, 0, sizeof *t);
    t->kind = k;
    t->name = name;
    t->size_ok = true;
}

void type_init_builtins(void) {
    if (g_bi_ready) {
        return;
    }
    g_bi_ready = 1;
    fill_bi(TY_BOOL, "bool");
    fill_bi(TY_CHAR, "char");
    fill_bi(TY_STR, "str");
    fill_bi(TY_I8, "i8");
    fill_bi(TY_I16, "i16");
    fill_bi(TY_I32, "i32");
    fill_bi(TY_I64, "i64");
    fill_bi(TY_I128, "i128");
    fill_bi(TY_I256, "i256");
    fill_bi(TY_U8, "u8");
    fill_bi(TY_U16, "u16");
    fill_bi(TY_U32, "u32");
    fill_bi(TY_U64, "u64");
    fill_bi(TY_U128, "u128");
    fill_bi(TY_U256, "u256");
    fill_bi(TY_F32, "f32");
    fill_bi(TY_F64, "f64");
    g_bi[TY_STR].size_ok = false;
}

Type *type_builtin(TypeKind k) {
    type_init_builtins();
    if (k <= TY_NONE || k > TY_STR || g_bi[k].kind == TY_NONE) {
        return NULL;
    }
    return &g_bi[k];
}

Type *type_new(Module *m, TypeKind k) {
    Type *t = ymalloc(sizeof *t);
    t->kind = k;
    if (m) {
        m->owned_types = yrealloc(m->owned_types, (size_t)(m->nowned + 1) * sizeof *m->owned_types);
        m->owned_types[m->nowned++] = t;
    }
    return t;
}

int type_bits(TypeKind k) {
    switch (k) {
    case TY_I8:
    case TY_U8:
        return 8;
    case TY_I16:
    case TY_U16:
        return 16;
    case TY_I32:
    case TY_U32:
    case TY_CHAR:
    case TY_F32:
        return 32;
    case TY_I64:
    case TY_U64:
    case TY_F64:
        return 64;
    case TY_I128:
    case TY_U128:
        return 128;
    case TY_I256:
    case TY_U256:
        return 256;
    default:
        return 0;
    }
}

bool type_is_signed(TypeKind k) {
    switch (k) {
    case TY_I8:
    case TY_I16:
    case TY_I32:
    case TY_I64:
    case TY_I128:
    case TY_I256:
        return true;
    default:
        return false;
    }
}

bool type_is_int(TypeKind k) {
    return type_bits(k) > 0 && k != TY_F32 && k != TY_F64 && k != TY_CHAR && k != TY_BOOL;
}

bool type_is_float(TypeKind k) {
    return k == TY_F32 || k == TY_F64;
}

bool type_is_numeric(TypeKind k) {
    return type_is_int(k) || type_is_float(k);
}

bool type_is_composite(const Type *t) {
    if (!t) {
        return false;
    }
    return t->kind == TY_STR || t->kind == TY_ARRAY || t->kind == TY_STRUCT;
}

Type *type_canon(Type *t) {
    return t;
}

bool type_eq(const Type *a, const Type *b) {
    if (a == b) {
        return true;
    }
    if (!a || !b || a->kind != b->kind) {
        return false;
    }
    if (a->kind == TY_ARRAY) {
        if (a->dynamic != b->dynamic || a->is_rect != b->is_rect || a->unsized_rect != b->unsized_rect ||
            a->runtime_shape != b->runtime_shape || a->rank != b->rank) {
            return false;
        }
        if (!a->dynamic && !a->unsized_rect && !a->runtime_shape) {
            for (int i = 0; i < a->rank; i++) {
                if (a->dims[i] != b->dims[i]) {
                    return false;
                }
            }
        }
        return type_eq(a->elem, b->elem);
    }
    if (a->kind == TY_FN) {
        if (a->nfn_params != b->nfn_params || a->nfn_results != b->nfn_results) {
            return false;
        }
        for (int i = 0; i < a->nfn_params; i++) {
            if (!type_eq(a->fn_params[i], b->fn_params[i])) {
                return false;
            }
        }
        for (int i = 0; i < a->nfn_results; i++) {
            if (!type_eq(a->fn_results[i], b->fn_results[i])) {
                return false;
            }
        }
        return true;
    }
    if (a->kind == TY_STRUCT || a->kind == TY_CLASS) {
        return false;
    }
    return true;
}

const char *type_kind_name(TypeKind k) {
    Type *t = type_builtin(k);
    return t && t->name ? t->name : "?";
}

static uint64_t align_up(uint64_t v, uint64_t a) {
    if (a <= 1) {
        return v;
    }
    uint64_t r = v % a;
    if (r == 0) {
        return v;
    }
    if (v > UINT64_MAX - (a - r)) {
        return UINT64_MAX;
    }
    return v + (a - r);
}

static int scalar_layout(TypeKind k, uint64_t *sz, uint64_t *al) {
    switch (k) {
    case TY_BOOL:
    case TY_I8:
    case TY_U8:
        *sz = 1;
        *al = 1;
        return 1;
    case TY_I16:
    case TY_U16:
        *sz = 2;
        *al = 2;
        return 1;
    case TY_I32:
    case TY_U32:
    case TY_CHAR:
    case TY_F32:
        *sz = 4;
        *al = 4;
        return 1;
    case TY_I64:
    case TY_U64:
    case TY_F64:
        *sz = 8;
        *al = 8;
        return 1;
    case TY_I128:
    case TY_U128:
        *sz = 16;
        *al = 16;
        return 1;
    case TY_I256:
    case TY_U256:
        *sz = 32;
        *al = 32;
        return 1;
    default:
        return 0;
    }
}

bool type_sizeof(Type *t, uint64_t *out_size) {
    if (!t) {
        return false;
    }
    if (t->layout_done) {
        if (!t->size_ok) {
            return false;
        }
        *out_size = t->size;
        return true;
    }
    uint64_t sz = 0, al = 1;
    if (scalar_layout(t->kind, &sz, &al)) {
        t->size = sz;
        t->align_ = al;
        t->size_ok = true;
        t->layout_done = true;
        *out_size = sz;
        return true;
    }
    if (t->kind == TY_ARRAY) {
        if (t->dynamic || t->unsized_rect || t->runtime_shape || t->rank < 1) {
            t->layout_done = true;
            t->size_ok = false;
            return false;
        }
        uint64_t es = 0;
        if (!type_sizeof(t->elem, &es)) {
            t->layout_done = true;
            t->size_ok = false;
            return false;
        }
        uint64_t n = 1;
        for (int i = 0; i < t->rank; i++) {
            if (t->dims[i] <= 0) {
                t->layout_done = true;
                t->size_ok = false;
                return false;
            }
            if (n > UINT64_MAX / (uint64_t)t->dims[i]) {
                t->layout_done = true;
                t->size_ok = false;
                return false;
            }
            n *= (uint64_t)t->dims[i];
        }
        if (es != 0 && n > UINT64_MAX / es) {
            t->layout_done = true;
            t->size_ok = false;
            return false;
        }
        t->size = n * es;
        t->align_ = t->elem->align_;
        t->size_ok = true;
        t->layout_done = true;
        *out_size = t->size;
        return true;
    }
    if (t->kind == TY_STRUCT) {
        if (t->incomplete) {
            return false;
        }
        t->incomplete = true;
        uint64_t off = 0;
        uint64_t maxa = 1;
        for (int i = 0; i < t->nfields; i++) {
            Type *ft = t->fields[i].type;
            if (!ft || ft->kind == TY_CLASS || ft->kind == TY_STR || ft->kind == TY_FN ||
                (ft->kind == TY_ARRAY && (ft->dynamic || ft->unsized_rect))) {
                t->incomplete = false;
                t->layout_done = true;
                t->size_ok = false;
                return false;
            }
            uint64_t fsz = 0;
            if (!type_sizeof(ft, &fsz)) {
                t->incomplete = false;
                t->layout_done = true;
                t->size_ok = false;
                return false;
            }
            uint64_t fa = ft->align_ ? ft->align_ : 1;
            if (fa > maxa) {
                maxa = fa;
            }
            off = align_up(off, fa);
            if (off > UINT64_MAX - fsz) {
                t->incomplete = false;
                t->layout_done = true;
                t->size_ok = false;
                return false;
            }
            off += fsz;
        }
        if (t->nfields == 0) {
            t->size = 0;
            t->align_ = 1;
        } else {
            t->align_ = maxa;
            t->size = align_up(off, maxa);
        }
        t->size_ok = true;
        t->layout_done = true;
        t->incomplete = false;
        *out_size = t->size;
        return true;
    }
    t->layout_done = true;
    t->size_ok = false;
    return false;
}
