#include "y1_std.h"
#include <limits.h>
#include <string.h>

/* Native layout shared with g1/compiler/runtime.il on the x86-64 targets. */
typedef struct QbeArray {
    void *data;
    uint64_t capacity, rows, columns;
    struct QbeArray *owner;
    int64_t generation;
    void *positions;
    uint64_t references;
    void (*retain)(void *);
    void (*drop)(void *);
    uint64_t stride;
    uint64_t traversals;
} QbeArray;

typedef struct {
    void *pointer;
    uint64_t owners;
} QbeResourceReference;

_Static_assert(sizeof(QbeArray) == 96 && offsetof(QbeArray, references) == 56,
               "QBE array ABI");

static uint64_t pointer_bits(const void *pointer) { return (uint64_t)(uintptr_t)pointer; }

static Y1Status string_result(Y1Context *ctx, uint64_t *slot, Y1String value) {
    Y1String *descriptor = y1_alloc(ctx, sizeof(*descriptor));
    if (!descriptor) return Y1_ERROR_MEMORY;
    *descriptor = value;
    *slot = pointer_bits(descriptor);
    return Y1_OK;
}

static Y1Status array_result(Y1Context *ctx, uint64_t *slot, void *data,
                             size_t length, bool references) {
    if (length > INT32_MAX) return y1_error_set(ctx, Y1_ERROR_RANGE, "array length overflow");
    QbeArray *array = y1_alloc(ctx, sizeof(*array));
    if (!array) return Y1_ERROR_MEMORY;
    if (!data) data = y1_alloc(ctx, 1);
    if (!data) return Y1_ERROR_MEMORY;
    *array = (QbeArray){.data=data, .capacity=length, .rows=length, .columns=1,
                        .owner=array, .references=references};
    *slot = pointer_bits(array);
    return Y1_OK;
}

static Y1Status strings_result(Y1Context *ctx, uint64_t *slot, Y1Strings strings) {
    if (strings.size > INT32_MAX || strings.size > SIZE_MAX / sizeof(Y1String *))
        return y1_error_set(ctx, Y1_ERROR_RANGE, "string array length overflow");
    const Y1String **elements = y1_alloc(ctx, strings.size * sizeof(*elements));
    if (!elements) return Y1_ERROR_MEMORY;
    for (size_t i = 0; i < strings.size; ++i) elements[i] = &strings.data[i];
    /* The descriptor pointers keep referencing the context-owned result. */
    return array_result(ctx, slot, elements, strings.size, false);
}

static Y1Strings strings_argument(Y1Context *ctx, const QbeArray *array) {
    if (array->rows > SIZE_MAX / sizeof(Y1String)) return (Y1Strings){0};
    Y1String *strings = y1_alloc(ctx, array->rows * sizeof(*strings));
    if (!strings) return (Y1Strings){0};
    const Y1String *const *items = array->data;
    for (size_t i = 0; i < array->rows; ++i) {
        strings[i] = items[i] ? *items[i] : (Y1String){"", 0};
    }
    return (Y1Strings){strings, array->rows};
}

static Y1Sockets socket_arguments(Y1Context *ctx, const QbeArray *array) {
    if (array->rows > SIZE_MAX / sizeof(Y1Socket *)) return (Y1Sockets){0};
    Y1Socket **sockets = y1_alloc(ctx, array->rows * sizeof(*sockets));
    if (!sockets) return (Y1Sockets){0};
    QbeResourceReference *const *items = array->data;
    for (size_t i = 0; i < array->rows; ++i) sockets[i] = items[i] ? items[i]->pointer : NULL;
    return (Y1Sockets){sockets, array->rows};
}

static Y1Status socket_result(Y1Context *ctx, uint64_t *slot, const QbeArray *source, Y1Sockets ready) {
    QbeResourceReference **elements = y1_alloc(ctx, ready.size * sizeof(*elements));
    if (!elements) return Y1_ERROR_MEMORY;
    QbeResourceReference *const *items = source->data;
    for (size_t i = 0; i < ready.size; ++i) {
        QbeResourceReference *matched = NULL;
        for (size_t j = 0; j < source->rows; ++j) {
            if (items[j] && items[j]->pointer == ready.data[i]) { matched = items[j]; break; }
        }
        if (!matched) return y1_error_set(ctx, Y1_ERROR_ABI, "unknown ready socket");
        ++matched->owners;
        elements[i] = matched;
    }
    return array_result(ctx, slot, elements, ready.size, true);
}

static double floating(uint64_t bits) {
    double value;
    memcpy(&value, &bits, sizeof(value));
    return value;
}

Y1Status y1_qbe_abs_extended(Y1Context *ctx, const Y1Int *input,
                             int32_t bits, bool sign, Y1Int **result) {
    Y1Int value;
    Y1Status status = y1_int_abs(ctx, *input, bits, sign, &value);
    if (status) return status;
    *result = y1_alloc(ctx, sizeof(**result));
    if (!*result) return Y1_ERROR_MEMORY;
    **result = value;
    return Y1_OK;
}

#define START(id) Y1Status y1_qbe_host_##id(Y1Context *ctx, const uint64_t *args, uint64_t *out) { \
    (void)args; (void)out;
#define DONE return Y1_OK; }
#define TRY(call) do { Y1Status status = (call); if (status) return status; } while (0)
#define POINTER(i) ((void *)(uintptr_t)args[i])
#define TEXT(i) (*(const Y1String *)POINTER(i))
#define I32(i) ((int32_t)args[i])
#define I64(i) ((int64_t)args[i])
#define ARRAY(i) ((const QbeArray *)POINTER(i))
#define BYTES(i) ((Y1Bytes){ARRAY(i)->data, ARRAY(i)->rows})
#define RT_INPUT(id, fn) START(id) Y1String text; bool more; TRY(fn(ctx,&text,&more)); \
    TRY(string_result(ctx,out,text)); out[1]=more; DONE
#define RT_CHOP(id, fn) START(id) Y1String updated; uint32_t removed; TRY(fn(ctx,TEXT(0),&updated,&removed)); \
    out[0]=removed; TRY(string_result(ctx,out+1,updated)); DONE
#define RT_CHOMP(id, fn) START(id) Y1String updated; int32_t removed; TRY(fn(ctx,TEXT(0),&updated,&removed)); \
    out[0]=(uint32_t)removed; TRY(string_result(ctx,out+1,updated)); DONE
#define RT_PUINT(id, fn) START(id) TRY(fn(ctx,TEXT(0),out)); DONE
#define RT_FCAST(id, fn) START(id) int64_t value; TRY(fn(ctx,floating(args[0]),&value)); out[0]=(uint64_t)value; DONE
#define RANDOM(id, fn, limit) START(id) double result; TRY(fn(ctx,limit,&result)); memcpy(out,&result,sizeof(result)); DONE
#define RT_RAND0(id, fn) RANDOM(id,fn,1.0)
#define RT_RAND1(id, fn) RANDOM(id,fn,floating(args[0]))
#define RT_SEED(id, fn) START(id) fn(ctx,args[0]); DONE
#define RT_WRITE(id, fn) START(id) size_t written; Y1Bytes bytes=BYTES(1); \
    TRY(fn(ctx,POINTER(0),bytes.data,bytes.size,&written)); \
    if(written>INT32_MAX) return y1_error_set(ctx,Y1_ERROR_RANGE,"file write count overflow"); out[0]=written; DONE
#define LINE(id, fn, scalar) START(id) Y1String text; bool more; TRY(fn(ctx,POINTER(0),scalar,&text,&more)); \
    TRY(string_result(ctx,out,text)); out[1]=more; DONE
#define RT_LINE(id, fn) LINE(id,fn,false)
#define RT_SCALAR(id, fn) LINE(id,fn,true)
#define RT_SEEK(id, fn) START(id) bool result; TRY(fn(ctx,POINTER(0),I64(1),I32(2),&result)); out[0]=result; DONE
#define RT_TELL(id, fn) START(id) int64_t result; TRY(fn(ctx,POINTER(0),&result)); out[0]=(uint64_t)result; DONE
#define RT_FILEBOOL(id, fn) START(id) bool result; TRY(fn(ctx,POINTER(0),&result)); out[0]=result; DONE
#define RT_FILENO(id, fn) START(id) int32_t result; TRY(fn(ctx,POINTER(0),&result)); out[0]=(uint32_t)result; DONE
#define RT_DIR_OPEN(id, fn) START(id) Y1Directory *result; TRY(fn(ctx,TEXT(0),&result)); out[0]=pointer_bits(result); DONE
#define RT_DIR_CLOSE(id, fn) RT_FILEBOOL(id,fn)
#define RT_DIR_READ(id, fn) START(id) Y1String text; bool more; TRY(fn(ctx,POINTER(0),&text,&more)); \
    TRY(string_result(ctx,out,text)); out[1]=more; DONE
#define RT_DIR_REWIND(id, fn) START(id) TRY(fn(ctx,POINTER(0))); DONE
#define RT_DIR_SEEK(id, fn) START(id) TRY(fn(ctx,POINTER(0),I32(1))); DONE
#define RT_DIR_TELL(id, fn) RT_FILENO(id,fn)
#define RT_FS_STAT(id, fn) START(id) Y1Stat stat; TRY(fn(ctx,TEXT(0),&stat)); \
    out[0]=stat.exists; out[1]=(uint64_t)stat.size; out[2]=stat.file; out[3]=stat.directory; DONE
#define RT_FS_MODE(id, fn) START(id) bool result; TRY(fn(ctx,TEXT(0),I32(1),&result)); out[0]=result; DONE
#define RT_FS_SIZE(id, fn) START(id) bool result; TRY(fn(ctx,TEXT(0),I64(1),&result)); out[0]=result; DONE
#define RT_GLOB(id, fn) START(id) Y1Strings result; TRY(fn(ctx,TEXT(0),&result)); TRY(strings_result(ctx,out,result)); DONE
#define RT_SOCK_OPEN(id, fn) START(id) Y1Socket *result; TRY(fn(ctx,TEXT(0),TEXT(1),&result)); out[0]=pointer_bits(result); DONE
#define RT_SOCK_PAIR(id, fn) START(id) Y1Socket *first,*second; TRY(fn(ctx,&first,&second)); \
    out[0]=pointer_bits(first); out[1]=pointer_bits(second); DONE
#define RT_SOCK_CLOSE(id, fn) RT_FILEBOOL(id,fn)
#define RT_SOCK_ADDR(id, fn) START(id) bool result; TRY(fn(ctx,POINTER(0),TEXT(1),I32(2),&result)); out[0]=result; DONE
#define RT_SOCK_INT(id, fn) START(id) bool result; TRY(fn(ctx,POINTER(0),I32(1),&result)); out[0]=result; DONE
#define RT_SOCK_ACCEPT(id, fn) START(id) Y1Socket *result; TRY(fn(ctx,POINTER(0),&result)); out[0]=pointer_bits(result); DONE
#define SEND(id, fn, flags) START(id) int32_t result; TRY(fn(ctx,POINTER(0),BYTES(1),flags,&result)); out[0]=(uint32_t)result; DONE
#define RT_SEND0(id, fn) SEND(id,fn,0)
#define RT_SEND1(id, fn) SEND(id,fn,I32(2))
#define RECV(id, fn, flags) START(id) Y1Bytes bytes; TRY(fn(ctx,POINTER(0),I32(1),flags,&bytes)); \
    TRY(array_result(ctx,out,(void *)bytes.data,bytes.size,false)); DONE
#define RT_RECV0(id, fn) RECV(id,fn,0)
#define RT_RECV1(id, fn) RECV(id,fn,I32(2))
#define RT_SOCK_NAME(id, fn) START(id) Y1String host; int32_t port; TRY(fn(ctx,POINTER(0),&host,&port)); \
    TRY(string_result(ctx,out,host)); out[1]=(uint32_t)port; DONE
#define RT_SOCK_SET(id, fn) RT_SOCK_ADDR(id,fn)
#define RT_SOCK_GET(id, fn) START(id) int32_t value; TRY(fn(ctx,POINTER(0),TEXT(1),&value)); out[0]=(uint32_t)value; DONE
#define RT_SOCK_SELECT(id, fn) START(id) Y1Sockets readers=socket_arguments(ctx,ARRAY(0)); \
    Y1Sockets writers=socket_arguments(ctx,ARRAY(1)); \
    if(!readers.data||!writers.data) return Y1_ERROR_MEMORY; \
    Y1Sockets readable,writable; Y1Status status=fn(ctx,readers,writers,I32(2),&readable,&writable); \
    y1_free(ctx,(void *)readers.data); y1_free(ctx,(void *)writers.data); if(status) return status; \
    TRY(socket_result(ctx,out,ARRAY(0),readable)); TRY(socket_result(ctx,out+1,ARRAY(1),writable)); \
    y1_free(ctx,(void *)readable.data); y1_free(ctx,(void *)writable.data); DONE
#define RUN_BYTES(id, fn, directory) START(id) Y1Strings argv=strings_argument(ctx,ARRAY(0)); \
    if(!argv.data) return Y1_ERROR_MEMORY; Y1ProcessResult result; \
    Y1Status status=fn(ctx,argv,BYTES(1),directory,&result); y1_free(ctx,(void *)argv.data); \
    if(status) return status; out[0]=(uint32_t)result.code; \
    TRY(array_result(ctx,out+1,(void *)result.output.data,result.output.size,false)); \
    TRY(array_result(ctx,out+2,(void *)result.error.data,result.error.size,false)); DONE
#define RT_RUN_BYTES1(id, fn) RUN_BYTES(id,fn,((Y1String){"",0}))
#define RT_RUN_BYTES2(id, fn) RUN_BYTES(id,fn,TEXT(2))
#define RT_PROCESS_START(id, fn) START(id) Y1Strings argv=strings_argument(ctx,ARRAY(0)); \
    if(!argv.data) return Y1_ERROR_MEMORY; \
    Y1Child *child; Y1Status status=fn(ctx,argv,TEXT(1),TEXT(2),&child); \
    y1_free(ctx,(void *)argv.data); if(status) return status; out[0]=pointer_bits(child); DONE
#define RT_PROCESS_WAIT(id, fn) START(id) const QbeArray *array=ARRAY(0); Y1Child *children[64]; \
    if(array->rows>sizeof(children)/sizeof(*children)) \
        return y1_error_set(ctx,Y1_ERROR_ARGUMENT,"process wait requires 1 to 64 handles"); \
    QbeResourceReference *const *references=array->data; \
    for(size_t i=0;i<array->rows;++i) children[i]=references[i]?references[i]->pointer:NULL; \
    int32_t selected,code; TRY(fn(ctx,children,array->rows,&selected,&code)); \
    out[0]=(uint32_t)selected; out[1]=(uint32_t)code; DONE
#define RT_ENV(id, fn) START(id) Y1String text; bool present; TRY(fn(ctx,TEXT(0),&text,&present)); \
    TRY(string_result(ctx,out,text)); out[1]=present; DONE
#define RT_PID(id, fn) START(id) TRY(fn(ctx,out)); DONE

/* The QBE emitter lowers these directly to their typed ABI or QBE operations. */
#define RT_ARGS(id, fn)
#define RT_ASSERT0(id, fn)
#define RT_ASSERT1(id, fn)
#define RT_CHR(id, fn)
#define RT_CLOSE(id, fn)
#define RT_CWD(id, fn)
#define RT_FABS(id, fn)
#define RT_FIND2(id, fn)
#define RT_FIND3(id, fn)
#define RT_FMT_C(id, fn)
#define RT_FMT_F(id, fn)
#define RT_FMT_I(id, fn)
#define RT_FMT_S(id, fn)
#define RT_FS_BOOL(id, fn)
#define RT_FS_BOOL2(id, fn)
#define RT_FS_STR(id, fn)
#define RT_FS_STR2(id, fn)
#define RT_IABS(id, fn)
#define RT_ICAST(id, fn)
#define RT_JOIN(id, fn)
#define RT_LENGTH(id, fn)
#define RT_MATH1(id, fn)
#define RT_MATH2(id, fn)
#define RT_OPEN(id, fn)
#define RT_ORDCHAR(id, fn)
#define RT_ORDSTR(id, fn)
#define RT_OUTPUT(id, fn)
#define RT_OUTPUT_I(id, fn)
#define RT_PINT(id, fn)
#define RT_PRINT(id, fn)
#define RT_READ(id, fn)
#define RT_RUN0(id, fn)
#define RT_RUN1(id, fn)
#define RT_RUN2(id, fn)
#define RT_STR1(id, fn)
#define RT_SUBSTR2(id, fn)
#define RT_SUBSTR3(id, fn)
#define RT_TERMINAL(id, fn)

#define Y_RUNTIME(id, module, signature, kind, symbol, effects) RT_##kind(id, symbol)
#define Y_BUILTIN(id, module, signature, handler, effects)
#include "../../builtins/table.def"
