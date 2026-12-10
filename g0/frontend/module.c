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
    // Most imports differ by both path and identity. Read each identity once
    // so scanning the module registry never reopens every preceding file.
    YFileIdentity identity = {0};
    bool identity_read = false;
    for (size_t i = 0; i < y->modules.size; ++i) {
        YModule *m = y->modules.data[i];
        bool same = !strcmp(m->file, path);
        if (!same && m->identity.valid) {
            if (!identity_read) {
                identity = y_file_identity(y, path);
                identity_read = true;
            }
            same = y_equal_file_identity(m->identity, identity);
        }
        if (same) {
            if (m->phase == 1)
                y_fail(y, loc, "[E1103] circular import of '%s'", path);
            return m->scope;
        }
    }
    YModule *m = y_alloc(y, sizeof(*m));
    m->file = path;
    m->identity = identity_read ? identity : y_file_identity(y, path);
    m->scope = y_env(y, y->prelude, path);
    m->phase = 1;
    y_push(y, &y->modules, m);
    YText source = y_load_source(y, path);
    m->tree = y_parse(y, source, path);
    if (!y->analysis)
        y1_free(y_runtime(y), source.data);
    y_check(y, m->tree, m->scope);
    m->phase = 2;
    return m->scope;
}
