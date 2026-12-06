#ifndef Y1_RUNTIME_H
#define Y1_RUNTIME_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Windows DLL exports are generated from public declarations in runtime_exports.def. */
#if defined(_WIN32) && defined(Y1_RUNTIME_SHARED) && !defined(Y1_RUNTIME_BUILD)
# define Y1_API __declspec(dllimport)
#else
# define Y1_API
#endif
#ifdef __cplusplus
extern "C" {
#endif

#define Y1_RUNTIME_ABI_VERSION 1u
typedef struct Y1Context Y1Context;
typedef struct Y1File Y1File;
typedef struct Y1Resource Y1Resource;
struct Y1StdAPI;
struct Y1CoreAPI;
typedef enum {
    Y1_OK, Y1_ERROR_MEMORY, Y1_ERROR_ARGUMENT, Y1_ERROR_RANGE,
    Y1_ERROR_UTF8, Y1_ERROR_IO, Y1_ERROR_ABI
} Y1Status;
/* Borrowed UTF-8 bytes, including embedded NUL. No ownership transfer. */
typedef struct { const char *data; size_t size; } Y1String;
/* 512-bit sign/magnitude intermediate; Y1 values are checked at their own width. */
typedef struct { uint32_t words[16]; bool negative; } Y1Int;
Y1_API Y1Int y1_int(int64_t);
Y1_API bool y1_int_zero(Y1Int);
Y1_API int y1_int_compare(Y1Int,Y1Int);
Y1_API bool y1_int_fits(Y1Int,int bits,bool sign);
Y1_API double y1_int_real(Y1Int);
Y1_API Y1Status y1_int_op(Y1Context *,const char *op,Y1Int,Y1Int,Y1Int *);
Y1_API Y1Status y1_int_parse(Y1Context *,Y1String,Y1Int *);
Y1_API Y1Status y1_int_text(Y1Context *,Y1Int,Y1String *);
Y1_API Y1Status y1_int_from_real(Y1Context *,double,Y1Int *);
Y1_API Y1Status y1_int_abs(Y1Context *,Y1Int,int bits,bool sign,Y1Int *);
Y1_API Y1Status y1_int_to_i64(Y1Context *,Y1Int,int64_t *);
Y1_API Y1Status y1_f64_to_i64(Y1Context *,double,int64_t *);
Y1_API Y1Status y1_str_to_i64(Y1Context *,Y1String,int64_t *);
Y1_API Y1Status y1_hex(Y1Context *,Y1String,uint64_t *);
Y1_API Y1Status y1_oct(Y1Context *,Y1String,uint64_t *);
Y1_API Y1Status y1_math_abs(Y1Context *,double,double *);
typedef struct {
    void *user;
    void *(*allocate)(void *user, size_t bytes);
    void (*release)(void *user, void *pointer);
} Y1Allocator;
typedef struct {
    const char *id, *module, *declaration;
    /* NULL means the overload still needs a VM adapter; never emit a call to it. */
    const char *runtime_symbol;
    const char *runtime_adapter;
    uint32_t effects;
} Y1BuiltinInfo;
Y1_API const Y1BuiltinInfo *y1_builtin_catalog(size_t *count);

/* Every returned allocation belongs to ctx; release it through this library.
 * Context destruction releases remaining allocations and open files.
 * One context is used by one thread at a time. NULL allocator uses malloc/free. */
Y1_API uint32_t y1_runtime_abi_version(void);
Y1_API Y1Context *y1_context_create(const Y1Allocator *allocator);
Y1_API void y1_context_destroy(Y1Context *ctx);
Y1_API const char *y1_error(const Y1Context *ctx);
Y1_API Y1Status y1_error_set(Y1Context *,Y1Status,const char *message);
Y1_API Y1Status y1_resource_close(Y1Context *,Y1Resource *,bool *);
Y1_API void *y1_alloc(Y1Context *ctx, size_t bytes);
Y1_API void y1_free(Y1Context *ctx, void *pointer);
Y1_API Y1Status y1_utf8_decode(Y1Context *, Y1String, size_t *offset, uint32_t *scalar);
Y1_API Y1Status y1_utf8_encode(Y1Context *, const uint32_t *, size_t, Y1String *);
Y1_API Y1Status y1_str_length(Y1Context *, Y1String, int32_t *);
Y1_API Y1Status y1_str_reverse(Y1Context *, Y1String, Y1String *);
Y1_API Y1Status y1_str_substr(Y1Context *, Y1String, int64_t start, int64_t count,
                               bool has_count, Y1String *);
Y1_API Y1Status y1_str_index(Y1Context *, Y1String, Y1String needle, int64_t start, int32_t *);
Y1_API Y1Status y1_str_rindex(Y1Context *, Y1String, Y1String needle, int64_t start, int32_t *);
Y1_API Y1Status y1_str_join(Y1Context *, Y1String separator, const Y1String *, size_t, Y1String *);
Y1_API Y1Status y1_str_lc(Y1Context *, Y1String, Y1String *);
Y1_API Y1Status y1_str_uc(Y1Context *, Y1String, Y1String *);
Y1_API Y1Status y1_str_fc(Y1Context *, Y1String, Y1String *);
Y1_API Y1Status y1_str_lcfirst(Y1Context *, Y1String, Y1String *);
Y1_API Y1Status y1_str_ucfirst(Y1Context *, Y1String, Y1String *);
Y1_API Y1Status y1_str_chop(Y1Context *, Y1String, Y1String *updated, uint32_t *removed);
Y1_API Y1Status y1_str_chomp(Y1Context *, Y1String, Y1String *updated, int32_t *removed);

#define Y1_MATH_UNARY(name, domain, message) Y1_API Y1Status y1_math_##name(Y1Context *, double, double *);
#include "y1_math.def"
#undef Y1_MATH_UNARY
Y1_API Y1Status y1_math_atan2(Y1Context *, double, double, double *);
Y1_API void y1_srand(Y1Context *, uint64_t seed);
Y1_API Y1Status y1_rand(Y1Context *, double upper, double *);

/* OS open failure is OK + NULL. Bad encoding/mode is a language error.
 * Handles remain valid for repeated close until their context is destroyed. */
Y1_API Y1Status y1_file_open(Y1Context *, Y1String path, Y1String mode, Y1File **);
Y1_API Y1Status y1_file_close(Y1Context *, Y1File *, bool *closed);
Y1_API Y1Status y1_file_read(Y1Context *, Y1File *, void *buffer, size_t count, size_t *read);
Y1_API Y1Status y1_file_write(Y1Context *, Y1File *, const void *buffer, size_t count, size_t *written);
Y1_API Y1Status y1_file_seek(Y1Context *, Y1File *, int64_t offset, int32_t origin, bool *);
Y1_API Y1Status y1_file_tell(Y1Context *, Y1File *, int64_t *);
Y1_API Y1Status y1_file_flush(Y1Context *, Y1File *, bool *);
Y1_API Y1Status y1_file_eof(Y1Context *, Y1File *, bool *);
Y1_API Y1Status y1_file_fileno(Y1Context *, Y1File *, int32_t *);
Y1_API Y1Status y1_file_binmode(Y1Context *, Y1File *, bool *);
Y1_API Y1Status y1_file_line(Y1Context *, Y1File *, bool one_scalar, Y1String *, bool *more);

/* Extensions use the host's table and context, without linking a private runtime.
 * Append fields when extending this table. Check version and struct_size before use.
 * Values and callbacks are borrowed for the duration of the host context. */
typedef struct {
    uint32_t abi_version;
    uint32_t struct_size;
    void *(*allocate)(Y1Context *, size_t);
    void (*release)(Y1Context *, void *);
    const char *(*error)(const Y1Context *);
    Y1Status (*str_length)(Y1Context *, Y1String, int32_t *);
    Y1Status (*str_reverse)(Y1Context *, Y1String, Y1String *);
    Y1Status (*utf8_decode)(Y1Context *, Y1String, size_t *, uint32_t *);
    Y1Status (*utf8_encode)(Y1Context *, const uint32_t *, size_t, Y1String *);
    const Y1BuiltinInfo *(*builtin_catalog)(size_t *);
    const struct Y1StdAPI *(*standard_api)(uint32_t version);
    const struct Y1CoreAPI *(*core_api)(uint32_t version);
} Y1RuntimeAPI;
Y1_API const Y1RuntimeAPI *y1_runtime_api(uint32_t requested_version);
#define Y1_CORE_ABI_VERSION 1u
typedef struct Y1CoreAPI {
    uint32_t abi_version,struct_size;
#define Y1_CORE_API(result,name,params) result (*y1_##name) params;
#include "y1_core_api.inc"
#undef Y1_CORE_API
} Y1CoreAPI;
Y1_API const Y1CoreAPI *y1_core_api(uint32_t version);

#ifdef __cplusplus
}
#endif
#endif
