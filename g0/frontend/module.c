#include "yy42.h"
#include "builtins.h"
#include "analysis.h"
#include <string.h>
#include <stdlib.h>
#include "platform.h"
#ifdef _WIN32
#include <direct.h>
#else
#include <unistd.h>
#endif
YEnv *y_import(Y *y, const char *from, const char *name, YLoc loc) {
    YEnv *builtin = y_builtin_module(y, name);
    if (builtin)
        return builtin;
    size_t length =
        strlen(from ? from : "") + strlen(name) + strlen(y->stdlib ? y->stdlib : "") + 16;
    char *path = y_alloc(y, length);
    bool relative = name[0] == '.';
    const char *last = from ? strrchr(from, '/') : NULL, *back = from ? strrchr(from, '\\') : NULL;
    if (back && (!last || back > last))
        last = back;
    bool found = false;
    for (int root = 0; root < 2 && !found; ++root) {
        if (relative && root == 0)
            continue;
        size_t dir = root == 0 ? strlen(y->stdlib) : last ? (size_t)(last - from) : 1;
        const char *base = root == 0 ? y->stdlib : last ? from : ".";
        memcpy(path, base, dir);
        path[dir] = '/';
        strcpy(path + dir + 1, name);
        size_t n = strlen(path);
        strcpy(path + n, ".y0");
        bool a = y_source_exists(y, path);
        strcpy(path + n, ".y1");
        bool b = y_source_exists(y, path);
        if (a && b)
            y_fail(y, loc, "[E1102] both .y0 and .y1 modules exist for import '%s' (including %s)", name, path);
        if (a) {
            strcpy(path + n, ".y0");
            found = true;
        }
        if (b)
            found = true;
    }
    if (!found)
        y_fail(y, loc, "[E1101] cannot resolve module '%s'; last paths checked: %.*s.y0 and %s",
               name, (int)(strlen(path) - 3), path, path);
    path = (char *)y_source_path(y, path);
    for (size_t i = 0; i < y->modules.size; ++i) {
        YModule *m = y->modules.data[i];
        if (!strcmp(m->file, path) || y_same_file(y,m->file,path)) {
            if (m->phase == 1)
                y_fail(y, loc, "[E1103] circular import of '%s'", path);
            return m->scope;
        }
    }
    YModule *m = y_alloc(y, sizeof(*m));
    m->file = path;
    m->scope = y_env(y, y->prelude, path);
    m->phase = 1;
    y_push(y, &y->modules, m);
    YVec saved_tokens = y->tokens;
    size_t cursor = y->cursor;
    m->tree = y_parse(y, y_load_source(y, path), path);
    y->tokens = saved_tokens;
    y->cursor = cursor;
    y_check(y, m->tree, m->scope);
    m->phase = 2;
    return m->scope;
}
