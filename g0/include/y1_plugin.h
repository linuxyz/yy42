#ifndef Y1_PLUGIN_H
#define Y1_PLUGIN_H

#include <stdint.h>

#ifdef _WIN32
#define Y1_PLUGIN_CALL __cdecl
#define Y1_PLUGIN_EXPORT __declspec(dllexport)
#else
#define Y1_PLUGIN_CALL
#define Y1_PLUGIN_EXPORT __attribute__((visibility("default")))
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define Y1_PLUGIN_ABI_VERSION 1u

typedef int32_t Y1PluginStatus;
enum {
    Y1_PLUGIN_OK, Y1_PLUGIN_BAD_ARGUMENT, Y1_PLUGIN_RUNTIME_ERROR, Y1_PLUGIN_NO_MEMORY
};

enum {
    Y1_PLUGIN_BOOL = 1, Y1_PLUGIN_CHAR,
    Y1_PLUGIN_I8, Y1_PLUGIN_I16, Y1_PLUGIN_I32, Y1_PLUGIN_I64,
    Y1_PLUGIN_U8, Y1_PLUGIN_U16, Y1_PLUGIN_U32, Y1_PLUGIN_U64,
    Y1_PLUGIN_F32, Y1_PLUGIN_F64, Y1_PLUGIN_ARRAY, Y1_PLUGIN_RECORD
};

#define Y1_PLUGIN_ARRAY_WRITABLE 1u

/* Contiguous row-major native values. Shape and data are borrowed only for the call. */
typedef struct {
    void *data;
    const uint64_t *shape;
    uint32_t rank, element, flags;
} Y1PluginArray;

/* Integer, character and bool values use signed_integer or unsigned_integer;
   f32 and f64 use real. Arrays use native-width elements, including uint8_t for bool.
   Record values use unsigned_integer for a state-owned handle (zero for a nil class). */
typedef struct {
    uint32_t kind;
    union {
        int64_t signed_integer;
        uint64_t unsigned_integer;
        double real;
        Y1PluginArray array;
    } as;
} Y1PluginValue;

typedef struct {
    char message[512];
} Y1PluginError;

typedef Y1PluginStatus (Y1_PLUGIN_CALL *Y1PluginInitialize)(void **state, Y1PluginError *);
typedef void (Y1_PLUGIN_CALL *Y1PluginCleanup)(void *state);
typedef Y1PluginStatus (Y1_PLUGIN_CALL *Y1PluginRelease)(void *state, uint64_t handle, Y1PluginError *);
typedef Y1PluginStatus (Y1_PLUGIN_CALL *Y1PluginInvoke)(
    void *state, const Y1PluginValue *arguments, uint32_t argument_count,
    Y1PluginValue *results, uint32_t result_count, Y1PluginError *);

typedef struct {
    uint32_t struct_size;
    const char *name, *signature;
    uint32_t argument_count, result_count;
    Y1PluginInvoke invoke;
    const char *description;
} Y1PluginFunction;

enum { Y1_PLUGIN_STRUCT = 1, Y1_PLUGIN_CLASS };
#define Y1_PLUGIN_FIELD_READONLY 1u
#define Y1_PLUGIN_FIELD_HAS_INITIALIZER 2u
#define Y1_PLUGIN_FIELD_RESERVED 4u
#define Y1_PLUGIN_TYPE_HAS_DESTRUCTOR 1u
#define Y1_PLUGIN_TYPE_HAS_LAYOUT 2u

typedef struct {
    uint32_t struct_size;
    const char *name, *type_signature;
    uint32_t flags;
    uint64_t byte_offset, byte_size, byte_alignment;
} Y1PluginField;

typedef struct {
    uint32_t struct_size;
    const char *name, *signature;
} Y1PluginMethod;

/* Nested types have qualified names such as Outer.Inner. HAS_LAYOUT describes
   the Y1 sizeof layout, not the ABI representation of a managed record handle;
   reserved fields have null names and signatures. Without HAS_LAYOUT all size,
   offset and alignment values are zero. */
typedef struct {
    uint32_t struct_size, kind, flags;
    const char *name, *signature;
    const Y1PluginField *fields;
    uint32_t field_count;
    const Y1PluginMethod *methods;
    uint32_t method_count;
    uint64_t byte_size, byte_alignment;
} Y1PluginType;

typedef struct {
    uint32_t struct_size;
    const char *name;
    const Y1PluginFunction *functions;
    uint32_t function_count;
    Y1PluginInitialize initialize;
    Y1PluginCleanup cleanup;
    const char *description;
    const Y1PluginType *types;
    uint32_t type_count;
    Y1PluginRelease release;
} Y1PluginModule;

typedef struct {
    uint32_t abi_version, struct_size;
    const Y1PluginModule *modules;
    uint32_t module_count;
} Y1PluginDescriptor;

/* Query has no side effects; descriptors remain valid while the library is loaded.
   Serialize callbacks into a library. After a runtime error, only cleanup is valid
   for that state. A BAD_ARGUMENT does not change the state. Release each owned
   result handle when done, or call cleanup to release every handle in the state.
   A handle may only be passed back to the same initialized state. */
typedef const Y1PluginDescriptor *(Y1_PLUGIN_CALL *Y1PluginQuery)(uint32_t host_abi_version);
const Y1PluginDescriptor *Y1_PLUGIN_CALL y1_plugin_query(uint32_t host_abi_version);

#ifdef __cplusplus
}
#endif
#endif
