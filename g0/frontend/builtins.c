#include "builtins.h"
#include <string.h>

YEnv *y_builtin_module(Y *y, const char *name) {
    for (size_t i = 0; i < y->modules.size; ++i) {
        YModule *m = y->modules.data[i];
        if (!strcmp(m->file, name))
            return m->scope;
    }
    return NULL;
}
void y_register_builtins(Y *y) {
    size_t count;const YBuiltin *descriptors=y_builtin_specs(&count);
    for (size_t i = 0; i < count; ++i) {
        const YBuiltin *spec = &descriptors[i];
        YEnv *env = y->prelude;
        if (*spec->module) {
            env = y_builtin_module(y, spec->module);
            if (!env) {
                YModule *m = y_alloc(y, sizeof(*m));
                m->file = spec->module;
                m->scope = env = y_env(y, y->prelude, spec->module);
                m->phase = 2;
                m->executed = true;
                y_push(y, &y->modules, m);
            }
        }
        size_t n = strlen(spec->declaration);
        char *source = y_alloc(y, n + 12);
        snprintf(source, n + 12, "extern{%s}", spec->declaration);
        YNode *tree = y_parse(y, (YText){source, strlen(source)}, "<builtin>");
        y_check(y, tree, env);
        YNode *block = tree->body.data[0];
        YNode *fn = block->body.data[0];
        fn->function->builtin = spec;
        y_push(y, &y->builtins, fn->function);
    }
}
