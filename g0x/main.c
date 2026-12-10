#include "compiler.h"
#include "analysis.h"
#include "platform.h"
#include <libtcc.h>
#include <stdlib.h>
#ifdef _WIN32
#include <wchar.h>
#else
#include <sys/stat.h>
#endif

#ifdef _WIN32
#define SUPPORT_LIBRARY "y1_g0x_support.dll"
#define NATIVE_FILE "program.exe"
#define PLUGIN_FILE "module.dll"
#else
#define SUPPORT_LIBRARY "liby1_g0x_support.so"
#define NATIVE_FILE "program"
#define PLUGIN_FILE "module.so"
#endif

typedef int (*ProgramEntry)(int, char **);
typedef enum { RUN, EXECUTABLE, PLUGIN } OutputMode;

typedef struct {
    Y *y;
    TCCState *tcc;
    YCOutput generated;
    const char *workspace;
    ProgramEntry entry;
    int script_index;
} Build;

static Y1String string(const char *text) {
    return (Y1String){text, strlen(text)};
}

static char *join(Y *y, const char *directory, const char *name) {
    size_t size = strlen(directory) + strlen(name) + 2;
    char *result = y_alloc(y, size);
    snprintf(result, size, "%s/%s", directory, name);
    return result;
}

static char *parent(Y *y, const char *filename) {
    char *directory = y_string(y, filename, strlen(filename));
    char *slash = strrchr(directory, '/');
#ifdef _WIN32
    char *backslash = strrchr(directory, '\\');
    if (backslash && (!slash || backslash > slash)) slash = backslash;
#endif
    if (!slash) return ".";
    slash[1] = 0;
    return directory;
}

static const char *temporary_directory(Y *y) {
#ifdef _WIN32
    wchar_t base[MAX_PATH], path[MAX_PATH];
    DWORD size = GetTempPathW(MAX_PATH, base);
    if (!size || size >= MAX_PATH) y_fail(y, (YLoc){0}, "cannot resolve the temporary directory");
    for (unsigned i = 0; i < 32; ++i) {
        if (!GetTempFileNameW(base, L"y1x", 0, path)) break;
        if (!DeleteFileW(path)) break;
        if (CreateDirectoryW(path, NULL)) return y_narrow(y, path).data;
        if (GetLastError() != ERROR_ALREADY_EXISTS) break;
    }
#else
    const char *base = getenv("TMPDIR");
    char *path = join(y, base && *base ? base : "/tmp", "y1-g0x-XXXXXX");
    if (mkdtemp(path)) return path;
#endif
    y_fail(y, (YLoc){0}, "cannot reserve a TinyCC workspace");
}

static void diagnostics(void *opaque, const char *message) {
    (void)opaque;
    fprintf(stderr, "%s\n", message);
}

static void tcc_check(Build *build, int status, const char *action) {
    if (status < 0) y_fail(build->y, (YLoc){0}, "[E1905] TinyCC %s failed", action);
}

static void compile_source(Y *y, YCOutput *generated, const char *source, void *context) {
    (void)y;
    (void)generated;
    Build *build = context;
    tcc_check(build, tcc_add_file(build->tcc, source), "compilation");
}

static bool exists(Y *y, const char *path) {
    bool found;
    y_runtime_check(y, y1_fs_exists(y_runtime(y), string(path), &found), (YLoc){0});
    return found;
}

static void publish_binary(Y *y, const char *source, const char *target) {
#ifdef _WIN32
    /* Older Windows C runtimes do not support exclusive fopen mode. */
    if (!CopyFileW(y_wide(y, (YText){(char *)source, strlen(source)}),
                   y_wide(y, (YText){(char *)target, strlen(target)}), TRUE))
        y_fail(y, (YLoc){target, 1, 1}, "[E1903] cannot create native output (Windows error %lu)",
               (unsigned long)GetLastError());
#else
    FILE *input = y_open_file(y, (YText){(char *)source, strlen(source)}, "rb");
    if (!input) y_fail(y, (YLoc){source, 1, 1}, "cannot read TinyCC native output");
    FILE *output = y_open_file(y, (YText){(char *)target, strlen(target)}, "wbx");
    if (!output) {
        fclose(input);
        y_fail(y, (YLoc){target, 1, 1}, "[E1903] cannot create native output");
    }
    unsigned char buffer[32768];
    size_t size;
    bool failed = false;
    while ((size = fread(buffer, 1, sizeof(buffer), input))) {
        if (fwrite(buffer, 1, size, output) != size) { failed = true; break; }
    }
    failed |= ferror(input) != 0;
    fclose(input);
    failed |= fclose(output) != 0;
    if (!failed) failed = chmod(target, 0755) != 0;
    if (failed) {
        remove(target);
        y_fail(y, (YLoc){target, 1, 1}, "cannot finish native output");
    }
#endif
}

static void install_support(Y *y, const char *directory, const char *name, bool required) {
    const char *source = join(y, y->executable_directory, name);
    const char *target = join(y, directory, name);
    if (y_same_file(y, source, target) || (!required && !exists(y, source))) return;
    if (exists(y, target)) {
        FILE *a = y_open_file(y, (YText){(char *)source, strlen(source)}, "rb");
        FILE *b = y_open_file(y, (YText){(char *)target, strlen(target)}, "rb");
        bool equal = a && b;
        unsigned char left[4096], right[4096];
        while (equal) {
            size_t n = fread(left, 1, sizeof(left), a);
            size_t m = fread(right, 1, sizeof(right), b);
            equal = n == m && !memcmp(left, right, n) && !ferror(a) && !ferror(b);
            if (n < sizeof(left)) break;
        }
        if (a) fclose(a);
        if (b) fclose(b);
        if (!equal) y_fail(y, (YLoc){target, 1, 1}, "[E1903] incompatible native support file");
        return;
    }
    y_c_copy(y, source, target, true);
}

static bool module_name(const char *name) {
    bool component = false;
    for (; *name; ++name) {
        unsigned char c = (unsigned char)*name;
        if (c == '/') {
            if (!component) return false;
            component = false;
        } else {
            if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                  (c >= '0' && c <= '9') || c == '_' || c == '-')) return false;
            component = true;
        }
    }
    return component;
}

static int compile(Build *build, int argc, char **argv) {
    Y *y = build->y;
    const char *output = NULL;
    const char *entry = NULL;
    const char *module = NULL;
    OutputMode mode = RUN;
    int script_index = 0;
    y_init(y);
    y->executable_directory = parent(y, y_executable_file(y, argv[0]));
    y->stdlib = join(y, y->executable_directory, "lib");
    for (int i = 1; i < argc; ++i) {
        const char *arg = argv[i];
        if (!strcmp(arg, "--help")) {
            puts("y1-g0x [--run] [--stdlib PATH] ENTRY [ARGS...]\n"
                 "y1-g0x --native -o EXECUTABLE [--stdlib PATH] ENTRY\n"
                 "y1-g0x --shared --module NAME -o LIBRARY [--stdlib PATH] ENTRY");
            return 0;
        }
        if (!strcmp(arg, "--native")) mode = EXECUTABLE;
        else if (!strcmp(arg, "--shared")) mode = PLUGIN;
        else if (!strcmp(arg, "--run")) mode = RUN;
        else if (!strcmp(arg, "-o") || !strcmp(arg, "--stdlib") || !strcmp(arg, "--module")) {
            if (++i == argc) y_fail(y, (YLoc){0}, "[E1901] missing value for %s", arg);
            if (!strcmp(arg, "-o")) output = argv[i];
            else if (!strcmp(arg, "--module")) module = argv[i];
            else y->stdlib = argv[i];
        } else if (arg[0] == '-') {
            y_fail(y, (YLoc){0}, "[E1901] unknown option: %s", arg);
        } else {
            entry = arg;
            script_index = i;
            break;
        }
    }
    bool native = mode != RUN;
    if (!entry) y_fail(y, (YLoc){0}, "[E1901] an entry file is required; use --help");
    if (native && (!output || script_index + 1 != argc))
        y_fail(y, (YLoc){0}, "[E1901] %s requires -o %s and one entry file",
               mode == PLUGIN ? "--shared" : "--native", mode == PLUGIN ? "LIBRARY" : "EXECUTABLE");
    if (mode == PLUGIN && (!module || !module_name(module)))
        y_fail(y, (YLoc){0}, "[E1901] --shared requires --module with a logical import name");
    if (mode != PLUGIN && module) y_fail(y, (YLoc){0}, "[E1901] --module requires --shared");
    if (!native && output) y_fail(y, (YLoc){0}, "[E1901] -o requires --native or --shared");
    if (output && exists(y, output)) y_fail(y, (YLoc){output, 1, 1}, "[E1903] output already exists");

    YNode *root = y_check_file(y, entry);
    build->workspace = temporary_directory(y);
    build->tcc = tcc_new();
    if (!build->tcc) y_fail(y, (YLoc){0}, "cannot create TinyCC compilation context");
    tcc_set_error_func(build->tcc, NULL, diagnostics);
    tcc_set_lib_path(build->tcc, join(y, y->executable_directory, "tinycc"));
    int output_type = mode == PLUGIN ? TCC_OUTPUT_DLL : native ? TCC_OUTPUT_EXE : TCC_OUTPUT_MEMORY;
    tcc_check(build, tcc_set_output_type(build->tcc, output_type), "setup");
    tcc_check(build, tcc_add_include_path(build->tcc, join(y, y->executable_directory, "include")), "include setup");
#ifdef _WIN32
    /* The bundled TinyCC headers predate this Windows UTF-16 conversion flag. */
    tcc_define_symbol(build->tcc, "WC_ERR_INVALID_CHARS", "0x00000080");
    if (native) tcc_check(build, tcc_set_options(build->tcc, "-Wl,-stack=67108864"), "stack setup");
    tcc_check(build, tcc_add_library(build->tcc, "shell32"), "shell32 setup");
#else
    if (native) tcc_check(build, tcc_set_options(build->tcc, "-Wl,-rpath=$ORIGIN"), "rpath setup");
    if (mode == PLUGIN) tcc_check(build, tcc_set_options(build->tcc, "-Wl,-Bsymbolic"), "plugin linking setup");
#endif
    YCOptions options = {.checks = Y_CHECK_ALL, .embedded_entry = !native, .entry = entry,
                         .plugin_module = module};
    build->generated.source_ready = compile_source;
    build->generated.source_context = build;
    y_emit_c(y, root, build->workspace, &options, &build->generated);
    if (!native && build->generated.resources.size)
        y_fail(y, (YLoc){0}, "[E1910] relative external libraries require --native");
    tcc_check(build, tcc_add_file(build->tcc, join(y, y->executable_directory, SUPPORT_LIBRARY)), "runtime linking");

    if (!native) {
        tcc_check(build, tcc_relocate(build->tcc), "relocation");
        void *symbol = tcc_get_symbol(build->tcc, "y1_g0x_entry");
        if (!symbol) y_fail(y, (YLoc){0}, "[E1905] TinyCC did not generate a Y1 entry point");
        _Static_assert(sizeof build->entry == sizeof symbol, "TinyCC entry pointer ABI");
        memcpy(&build->entry, &symbol, sizeof build->entry);
        build->script_index = script_index;
        return 0;
    }

    const char *binary = join(y, build->workspace, mode == PLUGIN ? PLUGIN_FILE : NATIVE_FILE);
    y_push(y, &build->generated.files, (void *)binary);
#ifdef _WIN32
    if (mode == PLUGIN)
        y_push(y, &build->generated.files, join(y, build->workspace, "module.def"));
#endif
    tcc_check(build, tcc_output_file(build->tcc, binary), "native linking");
    const char *directory = parent(y, output);
    install_support(y, directory, SUPPORT_LIBRARY, true);
#ifdef _WIN32
    install_support(y, directory, "libffi-8.dll", false);
#endif
    if (build->generated.resources.size) {
        size_t size = strlen(output) + sizeof ".lib";
        char *resources = y_alloc(y, size);
        snprintf(resources, size, "%s.lib", output);
        y_make_directory(y, resources);
        for (size_t i = 0; i < build->generated.resources.size; ++i) {
            YCResource *resource = build->generated.resources.data[i];
            y_c_copy(y, resource->file, join(y, resources, resource->name), true);
        }
    }
    publish_binary(y, binary, output);
    return 0;
}

int y_g0x_cli(int argc, char **argv) {
    y_binary_stdio();
    Build *build = calloc(1, sizeof(*build));
    Y *y = calloc(1, sizeof(*y));
    if (!build || !y) {
        free(build);
        free(y);
        return 1;
    }
    build->y = y;
    int result;
    if (setjmp(y->failure)) {
        YLoc loc = y->error_loc;
        if (loc.file) fprintf(stderr, "%s:%d:%d: error: %s\n", loc.file, loc.line, loc.column, y->error);
        else fprintf(stderr, "y1-g0x: error: %s\n", y->error);
        result = 1;
    } else {
        result = compile(build, argc, argv);
    }
    if (build->workspace) {
        const char *workspace = build->generated.directory ? build->generated.directory : build->workspace;
        build->workspace = NULL;
        y_c_clean(y, build->generated.files, workspace);
    }
    y_destroy(y);
    free(y);
    if (!result && build->entry)
        result = build->entry(argc - build->script_index, argv + build->script_index);
    if (build->tcc) tcc_delete(build->tcc);
    free(build);
    return result;
}
