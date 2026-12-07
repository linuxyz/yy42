#include "yy42.h"
#include <string.h>

YEnv *y_env(Y *y, YEnv *parent, const char *file) {
    YEnv *e = y_alloc(y, sizeof(*e));
    e->parent = parent;
    e->file = file;
    return e;
}
YBinding *y_find(YEnv *e, const char *name) {
    for (; e; e = e->parent)
        for (size_t i = 0; i < e->bindings.size; ++i) {
            YBinding *b = e->bindings.data[i];
            if (!strcmp(b->name, name))
                return b;
        }
    return NULL;
}
YBinding *y_bind(Y *y, YEnv *e, const char *name, YLoc loc) {
    for (size_t i = 0; i < e->bindings.size; ++i)
        if (!strcmp(((YBinding *)e->bindings.data[i])->name, name))
            y_fail(y, loc, "duplicate name: %s", name);
    YBinding *b = y_alloc(y, sizeof(*b));
    b->name = name;
    b->scope = e;
    b->slot_index = e->bindings.size;
    y_push(y, &e->bindings, b);
    return b;
}
YType *y_type(Y *y, const char *name) {
    for (size_t i = 0; i < y->types.size; ++i) {
        YType *t = y->types.data[i];
        if (t->name && !strcmp(t->name, name))
            return t;
    }
    return NULL;
}
YType *y_array_type(Y *y, YType *element, const int64_t *shape, size_t rank) {
    for (size_t i = 0; i < y->types.size; ++i) {
        YType *t = y->types.data[i];
        if (t->kind == Y_ARRAY && t->element == element && t->rank == rank &&
            !memcmp(t->shape, shape, rank * sizeof(*shape)))
            return t;
    }
    YType *t = y_alloc(y, sizeof(*t));
    t->kind = Y_ARRAY;
    t->element = element;
    t->rank = rank;
    t->shape = y_alloc(y, rank * sizeof(*shape));
    memcpy(t->shape, shape, rank * sizeof(*shape));
    bool fixed=true;size_t stride=1;
    for(size_t dimension=rank;dimension--;){
        if(shape[dimension]<=0 || (uint64_t)shape[dimension]>SIZE_MAX/stride){fixed=false;break;}
        stride*=(size_t)shape[dimension];
    }
    if(fixed){
        t->strides=y_alloc(y,rank*sizeof(*t->strides));stride=1;
        for(size_t dimension=rank;dimension--;){t->strides[dimension]=stride;stride*=(size_t)shape[dimension];}
    }
    t->name = "array";
    y_push(y, &y->types, t);
    return t;
}
YType *y_function_type(Y *y, YVec params, YVec results, const bool *ro) {
    for (size_t i = 0; i < y->types.size; ++i) {
        YType *t = y->types.data[i];
        if (t->kind != Y_FUNCTION || t->params.size != params.size ||
            t->results.size != results.size)
            continue;
        bool same = true;
        for (size_t j = 0; j < params.size; ++j)
            if (t->params.data[j] != params.data[j] || t->readonly[j] != (ro && ro[j]))
                same = false;
        for (size_t j = 0; j < results.size; ++j)
            if (t->results.data[j] != results.data[j])
                same = false;
        if (same)
            return t;
    }
    YType *t = y_alloc(y, sizeof(*t));
    t->kind = Y_FUNCTION;
    t->name = "fn";
    t->params = params;
    t->results = results;
    t->readonly = y_alloc(y, params.size * sizeof(bool));
    if (ro)
        memcpy(t->readonly, ro, params.size * sizeof(bool));
    y_push(y, &y->types, t);
    return t;
}
static bool region(YType *t){return t&&t->kind==Y_ARRAY&&t->shape[0]==-1;}
int y_match(YType *a, YType *b) {
    if (a == b)
        return 0;
    if (!a || !b)
        return -1;
    if (a->kind == Y_NIL && (b->kind == Y_CLASS || b->kind == Y_RESOURCE || b->kind == Y_FUNCTION))
        return 0;
    if (a->kind == Y_ARRAY && region(b) && a->rank == b->rank && a->element == b->element)
        return 50;
    if (a->kind == Y_FUNCTION && b->kind == Y_FUNCTION && a->params.size == b->params.size &&
        a->results.size == b->results.size) {
        for (size_t i = 0; i < a->params.size; ++i)
            if (a->params.data[i] != b->params.data[i] || b->readonly[i] && !a->readonly[i])
                return -1;
        for (size_t i = 0; i < a->results.size; ++i)
            if (a->results.data[i] != b->results.data[i])
                return -1;
        return 50;
    }
    if (a->kind == Y_INT && b->kind == Y_INT) {
        if (a->bits < b->bits && a->sign == b->sign)
            return 100 + b->bits - a->bits;
        if (a->bits < b->bits && !a->sign && b->sign)
            return 200 + b->bits - a->bits;
    }
    if (a->kind == Y_FLOAT && b->kind == Y_FLOAT && a->bits < b->bits)
        return 100 + b->bits - a->bits;
    if (a->kind == Y_INT && b->kind == Y_FLOAT && a->bits <= (b->bits == 32 ? 24 : 53))
        return 300 + b->bits;
    return -1;
}
