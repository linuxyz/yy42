#include "yy42.h"
#include "y1_std.h"
#include "builtins.h"
#ifdef Y1_COMPILER_ENTRY
#include "compiler.h"
#define y_cli y_compiler_cli
#endif
#include <string.h>
#include <stdlib.h>
#include <locale.h>

#include "platform.h"
#ifdef _WIN32
#include <shellapi.h>
#endif

#ifndef Y1_COMPILER_ENTRY
static void diagnostic(Y *y) {
    fprintf(stderr, "%s:%d:%d: error: %s\n",
            y->error_loc.file ? y->error_loc.file
            : y->entry        ? y->entry
                              : "<repl>",
            y->error_loc.line ? y->error_loc.line : 1,
            y->error_loc.column ? y->error_loc.column : 1, y->error);
}
static void show(Y *y, YValue v);
static void show_array(Y *y, YAggregate *a, size_t offset, size_t dim) {
    putchar('[');
    size_t stride = 1;
    for (size_t i = dim + 1; i < a->rank; ++i)
        stride *= (size_t)a->shape[i];
    for (size_t i = 0; i < (size_t)a->shape[dim]; ++i) {
        if (i)
            fputs(", ", stdout);
        if (dim + 1 == a->rank)
            show(y, a->items[offset + i]->value);
        else
            show_array(y, a, offset + i * stride, dim + 1);
    }
    putchar(']');
}
static void show(Y *y, YValue v) {
    if (v.type->kind == Y_STR) {
        putchar('"');
        fwrite(v.text.data, 1, v.text.size, stdout);
        putchar('"');
    } else if (v.type->kind == Y_CHAR) {
        putchar('\'');
        YText text = y_display(y, v);
        fwrite(text.data, 1, text.size, stdout);
        putchar('\'');
    } else if (v.type->kind == Y_ARRAY) {
        show_array(y, v.aggregate, 0, 0);
    } else {
        YText text = y_display(y, v);
        fwrite(text.data, 1, text.size, stdout);
    }
}
static bool complete(const char *s) {
    int depth = 0;
    bool quote = false, escape = false, comment = false, line = false;
    char delimiter = 0;
    for (size_t i = 0; s[i]; ++i) {
        char c = s[i], next = s[i + 1];
        if (line) {
            if (c == '\n')
                line = false;
            continue;
        }
        if (comment) {
            if (c == '*' && next == '/') {
                comment = false;
                ++i;
            }
            continue;
        }
        if (quote) {
            if (escape)
                escape = false;
            else if (c == '\\')
                escape = true;
            else if (c == delimiter)
                quote = false;
            continue;
        }
        if (c == '/' && next == '/') {
            line = true;
            ++i;
            continue;
        }
        if (c == '/' && next == '*') {
            comment = true;
            ++i;
            continue;
        }
        if (c == '"' || c == '\'') {
            quote = true;
            delimiter = c;
            continue;
        }
        if (c == '(' || c == '[' || c == '{')
            ++depth;
        if (c == ')' || c == ']' || c == '}')
            --depth;
    }
    size_t n = strlen(s);
    while (n && (s[n - 1] == '\n' || s[n - 1] == '\r' || s[n - 1] == ' ' || s[n - 1] == '\t'))
        --n;
    return depth <= 0 && !quote && !comment && (!n || !strchr("+-*/%&|^=?:,", s[n - 1]));
}
static int repl(Y *y) {
    YEnv *scope = y_env(y, y->prelude, "<repl>.y1");
    y->globals = y->current = scope;
    char *source = calloc(1, 1048576), *line = calloc(1, 65536);
    if (!source || !line) {
        free(source);
        free(line);
        return 1;
    }
    size_t used = 0;
    int status = 0;
    bool terminal = y_is_terminal(0) != 0;
    while (1) {
        if (terminal) {
            fputs(used ? "... " : "y1> ", stdout);
            fflush(stdout);
        }
        if (!fgets(line, 65536, stdin))
            break;
        if (line[0] == ':') {
            if (!strncmp(line, ":quit", 5))
                break;
            if (!strncmp(line, ":cancel", 7)) {
                used = 0;
                source[0] = 0;
                continue;
            }
            if (!strncmp(line, ":reset", 6)) {
                if (setjmp(y->failure)) {
                    diagnostic(y);
                    status = 1;
                    y->collecting = false;
            y->scalar_running = false;
            ++y->scalar_epoch;
                } else
                    y_collect(y, true);
                scope = y_env(y, y->prelude, "<repl>.y1");
                y->current = y->globals = scope;
                used = 0;
                source[0] = 0;
                continue;
            }
            if (!strncmp(line, ":help", 5)) {
                fputs(":help :type EXPR :cancel :reset :quit\n", stdout);
                continue;
            }
            if (strncmp(line, ":type ", 6)) {
                fputs("<repl>:1:1: error: unknown REPL command\n", stderr);
                status = 1;
                continue;
            }
        }
        volatile bool query = !strncmp(line, ":type ", 6);
        const char *part = query ? line + 6 : line;
        size_t n = strlen(part);
        if (used + n >= 1048576) {
            fputs("<repl>:1:1: error: input too large\n", stderr);
            status = 1;
            used = 0;
            continue;
        }
        memcpy(source + used, part, n + 1);
        used += n;
        if (!complete(source))
            continue;
        size_t bindings = scope->bindings.size;
        size_t functions = y->functions.size;
        size_t *overloads = y_alloc(y, bindings * sizeof(*overloads));
        for (size_t i = 0; i < bindings; ++i)
            overloads[i] = ((YBinding *)scope->bindings.data[i])->functions.size;
        volatile bool checked = false;
        if (setjmp(y->failure)) {
            diagnostic(y);
            status = 1;
            if (!checked) {
                y->functions.size = functions;
                scope->bindings.size = bindings;
                for (size_t i = 0; i < bindings; ++i)
                    ((YBinding *)scope->bindings.data[i])->functions.size = overloads[i];
            }
            for (size_t frame_index = y->frames.size; frame_index--;) {
                YEnv *frame = y->frames.data[frame_index];
                for (size_t cell_index = 0; cell_index < frame->owned.size; ++cell_index) {
                    YCell *cell = frame->owned.data[cell_index];
                    cell->alive = false;
                    y_invalidate(cell->value);
                }
            }
            y->returned_position = NULL;
            y->current = scope;
            y->active = NULL;
            y->receiver = NULL;
            y->depth = 0;
            y->frames.size = 0;
            y->temporaries.size = 0;
            y->collecting = false;
            y->scalar_running = false;
            ++y->scalar_epoch;
        } else {
            YNode *tree = y_parse(y, (YText){source, used}, "<repl>.y1");
            y_check(y, tree, scope);
            y_native_link_all(y);
            checked = true;
            YNode *last = tree->body.size ? tree->body.data[tree->body.size - 1] : NULL;
            if (query) {
                if (!last || !last->type)
                    y_fail(y, (YLoc){0}, "type query requires expression");
                puts(last->type->name);
            } else if (tree->body.size == 1 && last->kind == YN_CALL && last->op &&
                       !strcmp(last->op, "statement")) {
                size_t end = used;
                while (end && (source[end - 1] == '\n' || source[end - 1] == '\r' ||
                               source[end - 1] == ' '))
                    --end;
                if (end && source[end - 1] != ';') {
                    YValue v = y_eval(y, last->a);
                    if (v.type->kind != Y_VOID) {
                        show(y, v);
                        putchar('\n');
                    } else if (y->results.size) {
                        putchar('(');
                        for (size_t i = 0; i < y->results.size; ++i) {
                            if (i)
                                fputs(", ", stdout);
                            show(y, *(YValue *)y->results.data[i]);
                        }
                        puts(")");
                    }
                } else
                    y_exec(y, tree);
            } else
                y_exec(y, tree);
        }
        used = 0;
        source[0] = 0;
    }
    if (used) {
        fputs("<repl>:1:1: error: incomplete input\n", stderr);
        status = 1;
    }
    if (setjmp(y->failure)) {
        diagnostic(y);
        status = 1;
    } else
        y_collect(y, true);
    free(source);
    free(line);
    return status;
}
int y_cli(int argc, char **argv) {
    Y *y = calloc(1, sizeof(*y));
    if (!y)
        return 1;
    volatile int status = 0;
    if (setjmp(y->failure)) {
        diagnostic(y);
        y_destroy(y);
        free(y);
        return 1;
    }
    y_init(y);
    setlocale(LC_ALL, "");
    y_binary_stdio();
    char *path = y_executable_file(y, argv[0]);
    char *last = strrchr(path, '/');
#ifdef _WIN32
    char *back = strrchr(path, '\\');
    if (back && (!last || back > last))
        last = back;
#endif
    if (!last)
        y_fail(y, (YLoc){0}, "cannot resolve executable directory");
    y->executable_directory = y_string(y, path, (size_t)(last - path));
    path = y_alloc(y, strlen(y->executable_directory) + 5);
    sprintf(path, "%s/lib", y->executable_directory);
    y->stdlib = y_string(y, path, strlen(path));
    bool list = false, interactive = false;
    const char *modules = NULL;
    for (int i = 1; i < argc; ++i) {
        const char *a = argv[i];
        if (y->entry) {
            y->argc = argc - i;
            y->argv = argv + i;
            break;
        }
        if (!strcmp(a, "--stdlib")) {
            if (++i == argc)
                y_fail(y, (YLoc){0}, "--stdlib requires a path");
            y->stdlib = argv[i];
        } else if (!strcmp(a, "--check"))
            y->check = true;
        else if (!strcmp(a, "--no-warnings"))
            y->warnings = false;
        else if (!strcmp(a, "--list-builtins"))
            list = true;
        else if (!strcmp(a, "repl"))
            interactive = true;
        else if (!strcmp(a, "--emit-builtin-modules")) {
            if (++i == argc)
                y_fail(y, (YLoc){0}, "missing module output directory");
            modules = argv[i];
        } else if (!strcmp(a, "--version")) {
            puts("y1-g0 0.3.0 (C11 Y0/Y1 interpreter)");
            goto done;
        } else if (!strcmp(a, "--help")) {
            puts("y1-g0 [--check] [--stdlib path] entry.y0|entry.y1 [arguments...]\ny1-g0 [repl] "
                 "[--stdlib path]\ny1-g0 --list-builtins\ny1-g0 --emit-builtin-modules directory");
            goto done;
        } else if (!strcmp(a, "--")) {
            if (++i == argc)
                y_fail(y, (YLoc){0}, "missing entry file");
            y->entry = argv[i];
        } else if (a[0] == '-')
            y_fail(y, (YLoc){0}, "unknown option: %s", a);
        else
            y->entry = a;
    }
    if (list) {
        YText data = y_builtin_json(y);
        fwrite(data.data, 1, data.size, stdout);
        goto done;
    }
    if (modules) {
        for (size_t i = 0; i < y->modules.size; ++i) {
            YModule *m = y->modules.data[i];
            size_t size = strlen(modules) + strlen(m->file) + 8;
            char *name = y_alloc(y, size);
            snprintf(name, size, "%s/%s.y1", modules, m->file);
            for (char *p = name + 1; *p; ++p)
                if (*p == '/' || *p == '\\') {
                    char saved = *p;
                    *p = 0;
                    y_make_directory(y, name);
                    *p = saved;
                }
            FILE *out = fopen(name, "wb");
            if (!out)
                y_fail(y, (YLoc){name, 1, 1}, "cannot write module");
            fputs("// coding: utf-8\nextern {\n", out);
            for (size_t j = 0; j < y->builtins.size; ++j) {
                YFunction *f = y->builtins.data[j];
                if (!strcmp(f->builtin->module, m->file))
                    fprintf(out, "    %s\n", f->builtin->declaration);
            }
            fputs("}\n", out);
            fclose(out);
        }
        goto done;
    }
    if (interactive && y->entry)
        y_fail(y, (YLoc){0}, "repl does not accept an entry file");
    if (y->check && !y->entry)
        y_fail(y, (YLoc){0}, "--check requires an entry file");
    if (!y->entry) {
        status = repl(y);
        goto done;
    }
    Y1String *args=y_alloc(y,(size_t)y->argc*sizeof(*args));
    for(int i=0;i<y->argc;++i) args[i]=(Y1String){y->argv[i],strlen(y->argv[i])};
    y_runtime_check(y,y1_context_set_args(y_runtime(y),(Y1Strings){args,(size_t)y->argc}),(YLoc){0});
    y1_free(y_runtime(y),args);
    y->entry = y_absolute_file(y, y->entry);
    YNode *tree = y_parse(y, y_source(y, y_read(y, y->entry), y->entry), y->entry);
    YEnv *scope = y_env(y, y->prelude, y->entry);
    y->current = y->globals = scope;
    y_check(y, tree, scope);
    if (!y->check) {
        y_native_link_all(y);
        y_exec(y, tree);
        y_collect(y, true);
    }
done:
    y_destroy(y);
    free(y);
    return status;
}
#endif
#ifdef _WIN32
int main(void) {
    int argc;
    wchar_t **wide = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!wide)
        return 1;
    char **argv = calloc((size_t)argc + 1, sizeof(*argv));
    if (!argv) {
        LocalFree(wide);
        return 1;
    }
    bool failed = false;
    for (int i = 0; i < argc; ++i) {
        int n =
            WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide[i], -1, NULL, 0, NULL, NULL);
        if (!n) {
            failed = true;
            break;
        }
        argv[i] = calloc((size_t)n, 1);
        if (!argv[i]) {
            failed = true;
            break;
        }
        WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide[i], -1, argv[i], n, NULL, NULL);
    }
    LocalFree(wide);
    int result = failed ? 1 : y_cli(argc, argv);
    for (int i = 0; i < argc; ++i)
        free(argv[i]);
    free(argv);
    return result;
}

#else
int main(int argc, char **argv) {
    return y_cli(argc, argv);
}
#endif
