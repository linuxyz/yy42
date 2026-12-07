#include "yy42.h"
#include <string.h>
#include "platform.h"
#include "ffi.h"
#include <stdlib.h>
#include <math.h>
#ifndef _WIN32
#include <dlfcn.h>
#endif
#ifdef _WIN32
typedef HMODULE YLibrary;
#else
typedef void *YLibrary;
#endif

typedef ffi_status (*Prepare)(ffi_cif *, ffi_abi, unsigned, ffi_type *, ffi_type **);
typedef void (*Invoke)(ffi_cif *, void (*)(void), void *, void **);
typedef struct {
    YLibrary ffi;
    Prepare prepare;
    Invoke invoke;
    YVec libraries;
    const char *configuration;
} Native;
typedef struct {
    ffi_cif cif;
    ffi_type **params, *result;
    void (*symbol)(void);
} NativeCall;
static size_t aligned(size_t size, size_t alignment) {
    return (size + alignment - 1) / alignment * alignment;
}
void y_layout(Y *y, YType *t, size_t *size, size_t *align, YLoc loc) {
    if (t->kind == Y_INT || t->kind == Y_FLOAT) {
        *size = *align = (size_t)t->bits / 8;
        return;
    }
    if (t->kind == Y_BOOL) {
        *size = *align = 1;
        return;
    }
    if (t->kind == Y_CHAR) {
        *size = *align = 4;
        return;
    }
    if (t->kind == Y_RESOURCE) {
        *size = *align = sizeof(void *);
        return;
    }
    if (t->kind == Y_ARRAY && t->shape[0] >= 0) {
        size_t element;
        y_layout(y, t->element, &element, align, loc);
        *size = element;
        for (size_t i = 0; i < t->rank; ++i) {
            if ((uint64_t)t->shape[i] > SIZE_MAX / (*size ? *size : 1))
                y_fail(y, loc, "sizeof overflow");
            *size *= (size_t)t->shape[i];
        }
        return;
    }
    if (t->kind == Y_STRUCT) {
        *size = 0;
        *align = 1;
        for (size_t i = 0; i < t->fields.size; ++i) {
            size_t n, a;
            y_layout(y, ((YParam *)t->fields.data[i])->type, &n, &a, loc);
            if (a > *align)
                *align = a;
            *size = aligned(*size, a);
            if (n > SIZE_MAX - *size)
                y_fail(y, loc, "sizeof overflow");
            *size += n;
        }
        *size = aligned(*size, *align);
        return;
    }
    y_fail(y, loc, "sizeof unavailable for type");
}
static YLibrary load(Y *y, const char *name) {
#ifdef _WIN32
    return LoadLibraryW(y_wide(y, (YText){(char *)name, strlen(name)}));
#else
    (void)y;
    return dlopen(name, RTLD_NOW | RTLD_LOCAL);
#endif
}
static void *lookup(YLibrary library, const char *name) {
#ifdef _WIN32
    FARPROC address = GetProcAddress(library, name);
    void *out = NULL;
    _Static_assert(sizeof(out) == sizeof(address), "native address representation");
    memcpy(&out, &address, sizeof(out));
    return out;
#else
    return dlsym(library, name);
#endif
}
static void (*function_address(YLibrary library, const char *name))(void) {
    void *address = lookup(library, name);
    void (*out)(void) = NULL;
    _Static_assert(sizeof(out) == sizeof(address), "native function pointer representation");
    memcpy(&out, &address, sizeof(out));
    return out;
}
static void unload(YLibrary library) {
#ifdef _WIN32
    FreeLibrary(library);
#else
    dlclose(library);
#endif
}
static Native *native(Y *y, YLoc loc) {
    Native *n = y->native;
    if (n && n->ffi)
        return n;
    if (!n) n = y_alloc(y, sizeof(*n));
    y->native = n;
    const char *override = getenv("YY42_LIBFFI");
    if (override)
        n->ffi = load(y, override);
    if (!n->ffi)
#ifdef _WIN32
        n->ffi = load(y, "libffi-8.dll");
#else
        n->ffi = load(y, "libffi.so.8");
    if (!n->ffi)
        n->ffi = load(y, "libffi.so");
#endif
    if (!n->ffi)
        y_fail(y, loc, "libffi runtime unavailable; install the runtime or set YY42_LIBFFI");
    n->prepare = (Prepare)function_address(n->ffi, "ffi_prep_cif");
    n->invoke = (Invoke)function_address(n->ffi, "ffi_call");
    if (!n->prepare || !n->invoke)
        y_fail(y, loc, "libffi runtime unavailable");
    return n;
}
void y_native_configuration(Y *y,const char *configuration) {
    Native*n=y->native;if(!n){n=y_alloc(y,sizeof(*n));y->native=n;}n->configuration=configuration;
}
static ffi_type *ffi_scalar(Y *y, Native *n, const char *name, YLoc loc) {
    char key[64];
    snprintf(key, sizeof(key), "ffi_type_%s", name);
    ffi_type *type = lookup(n->ffi, key);
    if (!type)
        y_fail(y, loc, "libffi type unavailable: %s", name);
    return type;
}
static ffi_type *ffi_for(Y *y, Native *n, YType *t, YLoc loc) {
    if (t->kind == Y_VOID)
        return ffi_scalar(y, n, "void", loc);
    if (t->kind == Y_INT) {
        if (t->bits > 64)
            y_fail(y, loc, "unsupported C ABI parameter");
        char name[24];
        snprintf(name, sizeof(name), "%sint%d", t->sign ? "s" : "u", t->bits);
        return ffi_scalar(y, n, name, loc);
    }
    if (t->kind == Y_BOOL)
        return ffi_scalar(y, n, "uint8", loc);
    if (t->kind == Y_FLOAT)
        return ffi_scalar(y, n, t->bits == 32 ? "float" : "double", loc);
    if (t->kind == Y_RESOURCE)
        return ffi_scalar(y, n, "pointer", loc);
    if (t->kind == Y_STRUCT || t->kind == Y_ARRAY && t->shape[0] >= 0) {
        ffi_type *out = y_alloc(y, sizeof(*out));
        out->type = FFI_TYPE_STRUCT;
        size_t count = t->fields.size;
        if (t->kind == Y_ARRAY) {
            count = 1;
            for (size_t i = 0; i < t->rank; ++i)
                count *= (size_t)t->shape[i];
        }
        out->elements = y_alloc(y, (count + 1) * sizeof(*out->elements));
        for (size_t i = 0; i < count; ++i)
            out->elements[i] = ffi_for(
                y, n, t->kind == Y_ARRAY ? t->element : ((YParam *)t->fields.data[i])->type, loc);
        return out;
    }
    y_fail(y, loc, "unsupported C ABI type");
}
static YLibrary library(Y *y, Native *n, const char *name, YLoc loc) {
    const char *key = name && *name ? name : "c";
#ifdef _WIN32
    const char *filename = !strcmp(key, "c") ? "ucrtbase.dll" : key;
#else
    const char *filename = !strcmp(key, "c") ? "libc.so.6" : key;
#endif
    size_t config_size=strlen(y->stdlib)+sizeof("/libraries.conf");char*config=y_alloc(y,config_size);
    snprintf(config, config_size, "%s/libraries.conf", y->stdlib);
    FILE *f = y->native_program?NULL:y_open_file(y,(YText){config,strlen(config)},"rb");
    const char *remaining=n->configuration;
    if (f || remaining) {
        char line[32768];
        for (;;) {
            if(remaining){if(!*remaining)break;const char*end=strchr(remaining,'\n');size_t size=end?(size_t)(end-remaining):strlen(remaining);if(size>=sizeof(line))y_fail(y,loc,"native library mapping line too long");memcpy(line,remaining,size);line[size]=0;remaining=end?end+1:remaining+size;}
            else if(!fgets(line,sizeof(line),f))break;
            if (line[0] == '#')
                continue;
            char *equal = strchr(line, '=');
            if (!equal)
                continue;
            *equal++ = 0;
            size_t a = strlen(line);
            while (a && (line[a - 1] == ' ' || line[a - 1] == '\t' || line[a - 1] == '\r' ||
                         line[a - 1] == '\n'))
                line[--a] = 0;
            while (*equal == ' ' || *equal == '\t')
                ++equal;
            if (strcmp(line, key))
                continue;
            size_t size = strlen(equal);
            while (size &&
                   (equal[size - 1] == '\r' || equal[size - 1] == '\n' || equal[size - 1] == ' '))
                equal[--size] = 0;
            if (equal[0] == '.') {
                char *full = y_alloc(y, strlen(y->stdlib) + size + 2);
                sprintf(full, "%s/%s", y->stdlib, equal);
                filename = full;
            } else
                filename = y_string(y, equal, size);
        }
        if(f)fclose(f);
    }
    YLibrary lib = load(y, filename);
    if (!lib && filename == key) {
#ifdef _WIN32
        char *suffix = y_alloc(y, strlen(filename) + 5);
        sprintf(suffix, "%s.dll", filename);
        lib = load(y, suffix);
#else
        size_t size = strlen(filename) + strlen(y->executable_directory) + 16;
        char *suffix = y_alloc(y, size);
        sprintf(suffix, "%s/lib%s.so", y->executable_directory, filename);
        lib = load(y, suffix);
        if (!lib) {
            sprintf(suffix, "lib%s.so", filename);
            lib = load(y, suffix);
        }
#endif
    }
    if (!lib)
        y_fail(y, loc, "cannot load external library: %s", filename);
    y_push(y, &n->libraries, lib);
    return lib;
}
void y_native_link(Y *y, YFunction *f) {
    if (f->native_call || !f->external || f->builtin)
        return;
    Native *n = native(y, f->loc);
    NativeCall *call = y_alloc(y, sizeof(*call));
    call->params = y_alloc(y, f->params.size * sizeof(*call->params));
    for (size_t i = 0; i < f->params.size; ++i)
        call->params[i] = ffi_for(y, n, ((YParam *)f->params.data[i])->type, f->loc);
    call->result = ffi_for(y, n, f->results.size ? f->results.data[0] : y_type(y, "void"), f->loc);
#ifdef _WIN32
    ffi_abi abi = FFI_WIN64;
#else
    ffi_abi abi = FFI_DEFAULT_ABI;
#endif
    if (n->prepare(&call->cif, abi, (unsigned)f->params.size, call->result, call->params) != FFI_OK)
        y_fail(y, f->loc, "libffi rejected function ABI");
    YLibrary lib = library(y, n, f->library, f->loc);
    call->symbol = function_address(lib, f->external_symbol ? f->external_symbol : f->name);
    if (!call->symbol)
        y_fail(y, f->loc, "cannot resolve external symbol: %s", f->name);
    f->native_call = call;
}
void y_native_link_all(Y *y) {
    for (size_t i = 0; i < y->functions.size; ++i)
        y_native_link(y, y->functions.data[i]);
}
static void pack(Y *y, YValue v, YType *t, unsigned char *out, YLoc loc) {
    if (t->kind == Y_INT) {
        uint64_t n = (uint64_t)v.integer.words[0] + ((uint64_t)v.integer.words[1] << 32);
        if (v.integer.negative)
            n = 0 - n;
        memcpy(out, &n, (size_t)t->bits / 8);
        return;
    }
    if (t->kind == Y_BOOL) {
        out[0] = (unsigned char)v.boolean;
        return;
    }
    if (t->kind == Y_FLOAT) {
        if (t->bits == 32) {
            float n = (float)v.real;
            memcpy(out, &n, 4);
        } else
            memcpy(out, &v.real, 8);
        return;
    }
    if (t->kind == Y_RESOURCE) {
        void *pointer = v.aggregate ? v.aggregate->native : NULL;
        memcpy(out, &pointer, sizeof(pointer));
        return;
    }
    if (t->kind == Y_STRUCT) {
        size_t offset = 0;
        for (size_t i = 0; i < t->fields.size; ++i) {
            YType *field = ((YParam *)t->fields.data[i])->type;
            size_t size, align;
            y_layout(y, field, &size, &align, loc);
            offset = aligned(offset, align);
            pack(y, v.aggregate->items[i]->value, field, out + offset, loc);
            offset += size;
        }
        return;
    }
    if (t->kind == Y_ARRAY) {
        size_t size, align;
        y_layout(y, t->element, &size, &align, loc);
        for (size_t i = 0; i < v.aggregate->size; ++i)
            pack(y, v.aggregate->items[i]->value, t->element, out + size * i, loc);
        return;
    }
    y_fail(y, loc, "cannot marshal native value");
}
static YValue unpack(Y *y, const unsigned char *data, YType *t, YLoc loc) {
    YValue v = y_default(y, t);
    if (t->kind == Y_INT) {
        uint64_t n = 0;
        memcpy(&n, data, (size_t)t->bits / 8);
        v.integer.words[0] = (uint32_t)n;
        v.integer.words[1] = (uint32_t)(n >> 32);
        if (t->sign && ((n >> (t->bits - 1)) & 1)) {
            YInt limit = {0};
            limit.words[t->bits / 32] |= UINT32_C(1) << (t->bits % 32);
            v.integer = y_int_op(y, "-", v.integer, limit, loc);
        }
        return v;
    }
    if (t->kind == Y_BOOL) {
        if (*data > 1)
            y_fail(y, loc, "invalid native bool representation");
        v.boolean = *data != 0;
        return v;
    }
    if (t->kind == Y_FLOAT) {
        if (t->bits == 32) {
            float n;
            memcpy(&n, data, 4);
            v.real = n;
        } else
            memcpy(&v.real, data, 8);
        if (!isfinite(v.real))
            y_fail(y, loc, "non-finite native float");
        if (v.real == 0)
            v.real = 0;
        return v;
    }
    if (t->kind == Y_RESOURCE) {
        void *pointer;
        memcpy(&pointer, data, sizeof(pointer));
        if (pointer) {
            v.aggregate = y_alloc(y, sizeof(*v.aggregate));
            v.aggregate->native = pointer;
            v.aggregate->native_kind = "external";
            v.aggregate->type = t;
            y_push(y, &y->objects, v.aggregate);
        }
        return v;
    }
    if (t->kind == Y_STRUCT) {
        size_t offset = 0;
        for (size_t i = 0; i < t->fields.size; ++i) {
            YType *field = ((YParam *)t->fields.data[i])->type;
            size_t size, align;
            y_layout(y, field, &size, &align, loc);
            offset = aligned(offset, align);
            y_cell_set(v.aggregate->items[i],unpack(y, data + offset, field, loc));
            offset += size;
        }
        return v;
    }
    if (t->kind == Y_ARRAY) {
        size_t size, align;
        y_layout(y, t->element, &size, &align, loc);
        for (size_t i = 0; i < v.aggregate->size; ++i)
            y_cell_set(v.aggregate->items[i],unpack(y, data + size * i, t->element, loc));
        return v;
    }
    return v;
}
YValue y_native_call(Y *y, YFunction *f, YVec args, YLoc loc) {
    y_native_link(y, f);
    Native *n = y->native;
    NativeCall *call = f->native_call;
    void **pointers = y_alloc(y, args.size * sizeof(*pointers));
    for (size_t i = 0; i < args.size; ++i) {
        size_t size = call->params[i]->size;
        if (size < 16)
            size = 16;
        pointers[i] = y_alloc(y, size);
        pack(y, *(YValue *)args.data[i], ((YParam *)f->params.data[i])->type, pointers[i], loc);
    }
    size_t result_size = call->result->size;
    if (result_size < 16)
        result_size = 16;
    unsigned char *result = y_alloc(y, result_size);
    n->invoke(&call->cif, call->symbol, result, pointers);
    y->results = (YVec){0};
    YValue out = y_default(y, y_type(y, "void"));
    if (f->results.size) {
        out = unpack(y, result, f->results.data[0], loc);
        YValue *value = y_alloc(y, sizeof(*value));
        *value = out;
        y_push(y, &y->results, value);
    }
    return out;
}
void y_native_close(Y *y) {
    Native *n = y->native;
    if (!n)
        return;
    for (size_t i = 0; i < n->libraries.size; ++i)
        unload(n->libraries.data[i]);
    if (n->ffi)
        unload(n->ffi);
    y->native = NULL;
}
