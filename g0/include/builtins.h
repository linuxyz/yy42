#ifndef YY42_BUILTINS_H
#define YY42_BUILTINS_H
#include "yy42.h"

typedef enum {
    Y_EFFECT_NONE = 0,
    Y_EFFECT_FAIL = 1,
    Y_EFFECT_ALLOCATE = 2,
    Y_EFFECT_MUTATE = 4,
    Y_EFFECT_IO = 8,
    Y_EFFECT_FS = 16,
    Y_EFFECT_NETWORK = 32,
    Y_EFFECT_RANDOM = 64,
    Y_EFFECT_PROCESS = 128
} YEffects;
typedef struct {
    Y *y;
    const YBuiltin *spec;
    YFunction *function;
    YValue *arguments;
    YCell **places;
    size_t count;
    YLoc loc;
    YVec results;
    YValue result_values[8];
    void *result_slots[8];
} YBuiltinContext;
typedef void (*YBuiltinHandler)(YBuiltinContext *);
struct YBuiltin {
    const char *module, *declaration;
    YBuiltinHandler handler;
    unsigned effects;
    const char *id, *runtime_symbol, *runtime_adapter;
};
const YBuiltin *y_builtin_specs(size_t *);
YNumberUnary y_builtin_number_unary(const YBuiltin *);
YNumberBinary y_builtin_number_binary(const YBuiltin *);
#define Y_BUILTIN(id, module, signature, handler, effects)
#define Y_RUNTIME(id, module, signature, kind, symbol, effects) void y_adapter_##id(YBuiltinContext *);
#include "../builtins/table.def"
#undef Y_BUILTIN
#undef Y_RUNTIME
void y_register_builtins(Y *);
YValue y_builtin_call(Y *, YFunction *, YVec, YVec, YLoc);
void y_result(YBuiltinContext *, YValue);
void y_result_i32(YBuiltinContext *, int32_t);
void y_result_i64(YBuiltinContext *, int64_t);
void y_result_u64(YBuiltinContext *, uint64_t);
void y_result_f64(YBuiltinContext *, double);
void y_result_bool(YBuiltinContext *, bool);
void y_result_text(YBuiltinContext *, const char *, size_t);
int64_t y_arg_i64(YBuiltinContext *, size_t);
uint64_t y_arg_u64(YBuiltinContext *, size_t);
void y_assign(YBuiltinContext *, size_t, YValue);
double y_arg_number(YBuiltinContext *, size_t);
YText y_arg_text(YBuiltinContext *, size_t);
YEnv *y_builtin_module(Y *, const char *);
YText y_builtin_json(Y *);
#endif
