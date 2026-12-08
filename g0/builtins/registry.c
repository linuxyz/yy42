#include "builtins.h"
#include <string.h>
#include <stdlib.h>
#include <math.h>

#define Y_BUILTIN(id, module, signature, handler, effects) {module, signature, handler, effects, #id, NULL, NULL},
#define Y_RUNTIME(id, module, signature, kind, symbol, effects) {module, signature, y_adapter_##id, effects, #id, #symbol, #kind},
static const YBuiltin descriptors[] = {
#include "table.def"
};
#undef Y_BUILTIN
#undef Y_RUNTIME
const YBuiltin *y_builtin_specs(size_t *count){*count=sizeof(descriptors)/sizeof(*descriptors);return descriptors;}
/* Resolve the typed runtime entry while preparing the AST, not while calling. */
YNumberUnary y_builtin_number_unary(const YBuiltin *spec) {
    if(!spec || !spec->runtime_adapter || !spec->runtime_symbol || strcmp(spec->runtime_adapter,"MATH1"))return NULL;
#define Y1_MATH_UNARY(name, domain, message) if(!strcmp(spec->runtime_symbol,"y1_math_" #name))return y1_math_##name;
#include "y1_math.def"
#undef Y1_MATH_UNARY
    return NULL;
}
YNumberBinary y_builtin_number_binary(const YBuiltin *spec) {
    return spec && spec->runtime_adapter && spec->runtime_symbol && !strcmp(spec->runtime_adapter,"MATH2") &&
        !strcmp(spec->runtime_symbol,"y1_math_atan2") ? y1_math_atan2 : NULL;
}
const YBuiltin *y_builtin_spec(const char *id) {
    for(size_t i=0;i<sizeof(descriptors)/sizeof(*descriptors);++i)
        if(!strcmp(id,descriptors[i].id))return &descriptors[i];
    return NULL;
}
void y_result(YBuiltinContext *c, YValue v) {
    YValue *out = c->results.size < 8 ? &c->result_values[c->results.size] : y_alloc(c->y, sizeof(*out));
    *out = v;
    y_push(c->y, &c->results, out);
}
void y_result_i32(YBuiltinContext *c, int32_t v) {
    YValue out = {0};
    out.type = y_type(c->y, "i32");
    out.integer = y_int(v);
    y_result(c, out);
}
void y_result_i64(YBuiltinContext *c, int64_t v) {
    YValue out = {0};
    out.type = y_type(c->y, "i64");
    out.integer = y_int(v);
    y_result(c, out);
}
void y_result_u64(YBuiltinContext *c, uint64_t value) {
    YValue out = {0};
    out.type = y_type(c->y, "u64");
    out.integer.words[0] = (uint32_t)value;
    out.integer.words[1] = (uint32_t)(value >> 32);
    y_result(c, out);
}
uint64_t y_arg_u64(YBuiltinContext *c, size_t index) {
    if (index >= c->count || c->arguments[index].type->kind != Y_INT ||
        !y_int_fits(c->arguments[index].integer, 64, false))
        y_fail(c->y, c->loc, "builtin integer argument outside u64");
    YInt value = c->arguments[index].integer;
    return (uint64_t)value.words[0] + ((uint64_t)value.words[1] << 32);
}
void y_assign(YBuiltinContext *c, size_t index, YValue value) {
    if (index >= c->count || ((YParam *)c->function->params.data[index])->readonly ||
        !(c->spec->effects & Y_EFFECT_MUTATE))
        y_fail(c->y, c->loc, "readonly builtin parameter");
    if (!c->places || !c->places[index])
        y_fail(c->y, c->loc, "builtin parameter has no storage");
    y_write(c->y, c->places[index], value, c->loc);
}
void y_result_f64(YBuiltinContext *c, double v) {
    if (!isfinite(v))
        y_fail(c->y, c->loc, "non-finite numeric result");
    YValue out = {0};
    out.type = y_type(c->y, "f64");
    out.real = v == 0 ? 0 : v;
    y_result(c, out);
}
void y_result_bool(YBuiltinContext *c, bool v) {
    YValue out = {0};
    out.type = y_type(c->y, "bool");
    out.boolean = v;
    y_result(c, out);
}
void y_result_text(YBuiltinContext *c, const char *text, size_t n) {
    YValue out = {0};
    out.type = y_type(c->y, "str");
    out.text = (YText){y_string(c->y, text, n), n};
    size_t at = 0;
    while (at < n)
        y_decode(c->y, out.text, &at, c->loc);
    y_result(c, out);
}
int64_t y_arg_i64(YBuiltinContext *c, size_t at) {
    if (at >= c->count || c->arguments[at].type->kind != Y_INT)
        y_fail(c->y, c->loc, "builtin integer argument mismatch");
    YInt n = c->arguments[at].integer;
    if (!y_int_fits(n, 64, true))
        y_fail(c->y, c->loc, "builtin integer argument outside i64");
    uint64_t u = (uint64_t)n.words[0] + ((uint64_t)n.words[1] << 32);
    return n.negative ? (int64_t)(~u + 1) : (int64_t)u;
}
double y_arg_number(YBuiltinContext *c, size_t at) {
    if (at >= c->count)
        y_fail(c->y, c->loc, "builtin argument index");
    YValue v = c->arguments[at];
    if (v.type->kind == Y_FLOAT)
        return v.real;
    if (v.type->kind == Y_INT)
        return y_int_real(v.integer);
    y_fail(c->y, c->loc, "builtin numeric argument mismatch");
}
YText y_arg_text(YBuiltinContext *c, size_t at) {
    if (at >= c->count || c->arguments[at].type->kind != Y_STR)
        y_fail(c->y, c->loc, "builtin string argument mismatch");
    return c->arguments[at].text;
}
YValue y_builtin_call(Y *y, YFunction *f, YVec args, YVec places, YLoc loc) {
    if (args.size != f->params.size)
        y_fail(y, loc, "builtin argument arity mismatch");
    YBuiltinContext c = {0};
    c.y = y;
    c.spec = f->builtin;
    c.function = f;
    c.count = args.size;
    c.loc = loc;
    c.places = (YCell **)places.data;
    YValue arguments[8];
    c.arguments = args.size <= 8 ? arguments : y_alloc(y, args.size * sizeof(*c.arguments));
    c.results = (YVec){c.result_slots, 0, 8};
    for (size_t i = 0; i < args.size; ++i) {
        YValue v = *(YValue *)args.data[i];
        YParam *p = f->params.data[i];
        if (v.type != p->type)
            y_fail(y, loc, "builtin argument type mismatch");
        c.arguments[i] = v;
    }
    f->builtin->handler(&c);
    if (c.results.size != f->results.size)
        y_fail(y, loc, "builtin result arity mismatch: %s", f->name);
    for (size_t i = 0; i < c.results.size; ++i)
        if (((YValue *)c.results.data[i])->type != f->results.data[i])
            y_fail(y, loc, "builtin result type mismatch: %s", f->name);
    YValue result = c.results.size == 1 ? *(YValue *)c.results.data[0] : y_default(y, y_type(y, "void"));
    if (c.results.size <= 8) {
        for (size_t i = 0; i < c.results.size; ++i) {
            y->host_results[i] = *(YValue *)c.results.data[i];
            y->host_result_slots[i] = &y->host_results[i];
        }
        y->results = (YVec){y->host_result_slots, c.results.size, 8};
    } else {
        /* Preserve a growing extension interface without returning stack slots. */
        y->results = (YVec){0};
        for (size_t i = 0; i < c.results.size; ++i) {
            YValue *value = y_alloc(y, sizeof(*value)); *value = *(YValue *)c.results.data[i];
            y_push(y, &y->results, value);
        }
    }
    if (c.arguments != arguments) y1_free(y_runtime(y), c.arguments);
    if (c.results.data != c.result_slots) y1_free(y_runtime(y), c.results.data);
    return result;
}
static size_t escaped(char *out, const char *s) {
    size_t n = 0;
    out[n++] = '"';
    for (; *s; ++s) {
        if (*s == '"' || *s == '\\')
            out[n++] = '\\';
        out[n++] = *s;
    }
    out[n++] = '"';
    return n;
}
YText y_builtin_json(Y *y) {
    size_t capacity = 2;
    for (size_t i = 0; i < sizeof(descriptors) / sizeof(*descriptors); ++i)
        capacity +=
            strlen(descriptors[i].module) * 2 + strlen(descriptors[i].declaration) * 2 + strlen(descriptors[i].id) * 2 +
            (descriptors[i].runtime_symbol ? strlen(descriptors[i].runtime_symbol) * 2 : 0) + 256;
    char *out = y_alloc(y, capacity);
    size_t n = 0;
    out[n++] = '[';
    for (size_t i = 0; i < sizeof(descriptors) / sizeof(*descriptors); ++i) {
        const YBuiltin *s = &descriptors[i];
        YFunction *f = y->builtins.data[i];
        if (i)
            out[n++] = ',';
        n += (size_t)sprintf(out + n, "\n{\"module\":");
        n += escaped(out + n, s->module);
        n += (size_t)sprintf(out + n, ",\"name\":");
        n += escaped(out + n, f->name);
        n += (size_t)sprintf(out + n, ",\"signature\":");
        n += escaped(out + n, s->declaration);
        n += (size_t)sprintf(out + n, ",\"effects\":%u,\"id\":", s->effects);
        n += escaped(out + n, s->id);
        n += (size_t)sprintf(out + n, ",\"runtime_symbol\":");
        if (s->runtime_symbol) n += escaped(out + n, s->runtime_symbol);
        else { memcpy(out + n, "null", 4); n += 4; }
        n += (size_t)sprintf(out + n, ",\"runtime_adapter\":");
        if (s->runtime_adapter) n += escaped(out + n, s->runtime_adapter);
        else { memcpy(out + n, "null", 4); n += 4; }
        out[n++] = '}';
    }
    out[n++] = ']';
    out[n++] = '\n';
    return (YText){out, n};
}
