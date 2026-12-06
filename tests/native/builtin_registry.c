#include "builtins.h"
#include <stdlib.h>
#include <string.h>

static void twice(YBuiltinContext *c) {
    y_result_i64(c, y_arg_i64(c, 0) * 2);
}
static void no_result(YBuiltinContext *c) {
    (void)c;
}
static void wrong_type(YBuiltinContext *c) {
    y_result_bool(c, true);
}
static void invalid_write(YBuiltinContext *c) {
    y_assign(c, 0, c->arguments[0]);
}
static bool rejects(Y *y, YFunction *f, YVec args, const char *message) {
    if (setjmp(y->failure))
        return strstr(y->error, message) != NULL;
    y_builtin_call(y, f, args, (YVec){0}, (YLoc){"<registry-test>", 1, 1});
    return false;
}
int main(void) {
    Y *y = calloc(1, sizeof(*y));
    if (!y)
        return 1;
    if (setjmp(y->failure)) {
        fprintf(stderr, "%s\n", y->error);
        y_destroy(y);
        free(y);
        return 1;
    }
    y_init(y);
    YParam parameter = {0};
    parameter.type = y_type(y, "i32");
    YFunction f = {0};
    f.name = "twice";
    y_push(y, &f.params, &parameter);
    y_push(y, &f.results, y_type(y, "i64"));
    YValue input = {0};
    input.type = parameter.type;
    input.integer = y_int(21);
    YVec args = {0};
    y_push(y, &args, &input);
    YBuiltin spec = {.module="", .declaration="fn twice(i32 value) i64;", .handler=twice, .effects=Y_EFFECT_NONE};
    f.builtin = &spec;
    YValue result = y_builtin_call(y, &f, args, (YVec){0}, (YLoc){0});
    bool ok = result.type == y_type(y, "i64") && !y_int_compare(result.integer, y_int(42));
    ok = ok && rejects(y, &f, (YVec){0}, "argument arity");
    input.type = y_type(y, "i64");
    ok = ok && rejects(y, &f, args, "argument type");
    input.type = parameter.type;
    spec.handler = no_result;
    ok = ok && rejects(y, &f, args, "result arity");
    spec.handler = wrong_type;
    ok = ok && rejects(y, &f, args, "result type");
    spec.handler = invalid_write;
    parameter.readonly = true;
    spec.effects = Y_EFFECT_MUTATE;
    ok = ok && rejects(y, &f, args, "readonly builtin parameter");
    y_destroy(y);
    free(y);
    puts(ok ? "6 builtin registry checks passed" : "builtin registry checks failed");
    return ok ? 0 : 1;
}
