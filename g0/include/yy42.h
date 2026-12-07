#ifndef YY42_H
#define YY42_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <setjmp.h>
#include "y1_runtime.h"

typedef struct Y Y;
typedef struct YType YType;
typedef struct YNode YNode;
typedef struct YEnv YEnv;
typedef struct YCell YCell;
typedef struct YFunction YFunction;
typedef struct YAggregate YAggregate;
typedef struct YBuiltin YBuiltin;
typedef struct YScalarPlan YScalarPlan;
typedef struct YFlow YFlow;
typedef struct {
    const char *file;
    YEnv *scope;
    YNode *tree;
    int phase;
    bool executed;
} YModule;
typedef struct {
    const char *file;
    int line, column;
} YLoc;
typedef Y1Int YInt;
typedef struct {
    char *data;
    size_t size;
} YText;
typedef struct {
    void **data;
    size_t size, capacity;
} YVec;
typedef enum {
    Y_VOID,
    Y_INT,
    Y_FLOAT,
    Y_BOOL,
    Y_CHAR,
    Y_STR,
    Y_STRUCT,
    Y_CLASS,
    Y_ARRAY,
    Y_FUNCTION,
    Y_NIL,
    Y_MODULE,
    Y_RESOURCE
} YKind;
struct YType {
    YKind kind;
    const char *name;
    int bits;
    bool sign;
    YType *element;
    int64_t *shape;
    size_t *strides;
    size_t rank;
    YVec params, results, fields, methods;
    bool *readonly;
    YEnv *scope;
    YFunction *destructor;
    YVec dimensions;
};
typedef struct {
    YType *type;
    YInt integer;
    double real;
    bool boolean;
    uint32_t character;
    YText text;
    YAggregate *aggregate;
    YFunction *function;
    YCell *receiver;
    YEnv *module;
} YValue;
struct YCell {
    bool alive, readonly, temporary_argument, scalar_dirty;
    YCell *alias;
    int64_t scalar;
    YValue value;
};
/* Keep the register-sized cache synchronized at every generic cell write. */
static inline void y_cell_set(YCell *cell, YValue value) {
    cell->value=value;
    cell->scalar=0;
    if(value.type && value.type->kind==Y_BOOL) cell->scalar=value.boolean;
    else if(value.type && value.type->kind==Y_INT && value.type->bits<=32) {
        int64_t magnitude=value.integer.words[0];
        cell->scalar=value.integer.negative?-magnitude:magnitude;
    }
}
struct YAggregate {
    YCell **items;
    size_t size, capacity;
    int64_t *shape;
    size_t rank;
    void *native;
    const char *native_kind;
    bool closed, marked, finalizing;
    YType *type;
    YFunction *release;
    bool storage_dead;
    YAggregate *borrow_source;
};
typedef enum {
    YT_END,
    YT_WORD,
    YT_NUMBER,
    YT_STRING,
    YT_CHARACTER,
    YT_SYMBOL,
    YT_NEWLINE
} YTokenKind;
typedef struct {
    YTokenKind kind;
    YText text;
    YLoc loc;
} YToken;
typedef enum {
    YN_EMPTY,
    YN_BLOCK,
    YN_LITERAL,
    YN_NAME,
    YN_UNARY,
    YN_BINARY,
    YN_CONDITIONAL,
    YN_CALL,
    YN_MEMBER,
    YN_INDEX,
    YN_ARRAY,
    YN_RECORD,
    YN_NEW,
    YN_SIZEOF,
    YN_VARIABLE,
    YN_FUNCTION,
    YN_TYPE,
    YN_ALIAS,
    YN_IMPORT,
    YN_ASSIGN,
    YN_IF,
    YN_WHILE,
    YN_FOR,
    YN_EACH,
    YN_SWITCH,
    YN_RETURN,
    YN_BREAK,
    YN_CONTINUE
} YNodeKind;
struct YNode {
    YValue (*native_value)(Y *, YNode *);
    YCell *(*native_place)(Y *, YNode *);
    YFlow (*native_statement)(Y *, YNode *);
    YNodeKind kind;
    YToken token;
    const char *name, *op, *path;
    YNode *a, *b, *c, *first, *second, *third;
    YVec body, left, right, labels, arms;
    YType *type, *syntax;
    YValue *literal_value;
    unsigned char fast_mode, fast_opcode, fast_statement;
    bool prepared, fixed_index;
    size_t fixed_offset;
    YScalarPlan *scalar_plan;
    YFunction *function;
    YEnv *module;
    bool readonly, is_class, location, writable, fallback, copy_arg, readonly_path;
    int field;
    /* One-based field indexes selected at the permitted implicit-match sites. */
    int rhs_field, *argument_fields;
    void *binding;
};
typedef struct {
    const char *name;
    YType *type;
    bool readonly;
    YNode *initial;
    YLoc loc;
    int argument_field;
} YParam;
struct YFunction {
    const char *name, *library, *external_symbol;
    YVec params, results;
    YNode *body;
    YEnv *scope;
    YType *type, *owner;
    const YBuiltin *builtin;
    bool external, mutates_shape, returns_position, result_readonly;
    YLoc loc;
    void *native_call;
};
typedef struct {
    const char *name;
    YType *type;
    YValue value;
    YCell *cell;
    YVec functions;
    YNode *initial;
    bool readonly, is_type, initialized, borrowed;
    YEnv *scope;
    size_t slot_index;
    YAggregate *scalar_array;
    uint64_t scalar_epoch;
} YBinding;
struct YEnv {
    YEnv *parent;
    YVec bindings, params, owned;
    const char *file;
    YType *owner;
    size_t scalar_capacity;
    int64_t *scalar_values;
    YCell **scalar_cells, **scalar_locations;
    YBinding **scalar_bindings;
    YAggregate **scalar_arrays;
    YVec scalar_dirty;
};
struct YFlow {
    int flow;
    YVec values;
    YCell *position;
};
struct Y {
    Y1Context *runtime;
    void *native;
    YVec tokens, types, modules, builtins, functions, objects, frames, temporaries;
    YVec temporary_storage;
    size_t cursor;
    YEnv *prelude, *current, *globals;
    YFunction *active;
    YType *boolean_type;
    YValue *receiver;
    YCell *returned_position;
    YVec results;
    const char *stdlib, *entry, *executable_directory;
    int argc;
    char **argv;
    bool check, warnings, collecting, scalar_running;
    bool native_program;
    unsigned native_checks;
    uint64_t scalar_epoch;
    void *scalar_context;
    int depth, loops;
    jmp_buf failure;
    YLoc error_loc;
    char error[1024];
    uint64_t steps, step_limit, next_collection;
};
Y1Context *y_runtime(Y *);
void y_runtime_check(Y *, Y1Status, YLoc);
void *y_alloc(Y *, size_t);
char *y_string(Y *, const char *, size_t);
void y_push(Y *, YVec *, void *);
_Noreturn void y_fail(Y *, YLoc, const char *, ...);
void y_destroy(Y *);
YText y_read(Y *, const char *);
YText y_source(Y *, YText, const char *);
uint32_t y_decode(Y *, YText, size_t *, YLoc);
YText y_utf8(Y *, const uint32_t *, size_t);
bool y_text_eq(YText, YText);
YInt y_int(int64_t);
int y_int_compare(YInt, YInt);
bool y_int_zero(YInt);
bool y_int_fits(YInt, int, bool);
YInt y_int_parse(Y *, YText, YLoc);
YInt y_int_op(Y *, const char *, YInt, YInt, YLoc);
YText y_int_text(Y *, YInt);
double y_int_real(YInt);
YInt y_int_from_real(Y *, double, YLoc);
YValue y_number(Y *, YToken);
void y_lex(Y *, YText, const char *);
YNode *y_parse(Y *, YText, const char *);
YType *y_type(Y *, const char *);
YType *y_array_type(Y *, YType *, const int64_t *, size_t);
YType *y_function_type(Y *, YVec, YVec, const bool *);
void y_init(Y *);
YEnv *y_env(Y *, YEnv *, const char *);
YBinding *y_find(YEnv *, const char *);
YBinding *y_bind(Y *, YEnv *, const char *, YLoc);
YType *y_infer(Y *, YNode *, YType *);
void y_check(Y *, YNode *, YEnv *);
void y_prepare(Y *, YNode *);
void y_flush_scalar(Y *);
YEnv *y_import(Y *, const char *, const char *, YLoc);
YValue y_default(Y *, YType *);
YValue y_copy(Y *, YValue);
YValue y_convert(Y *, YValue, YType *, YLoc);
YCell *y_cell(Y *, YValue, bool);
YCell *y_locate(Y *, YNode *);
YValue y_eval(Y *, YNode *);
YFlow y_exec(Y *, YNode *);
YValue y_call(Y *, YFunction *, YVec, YCell *, YLoc);
bool y_function_exported(YFunction *);
void y_append(Y *, YAggregate *, YValue);
void y_write(Y *, YCell *, YValue, YLoc);
void y_invalidate(YValue);
void y_end_storage(YAggregate *);
void y_layout(Y *, YType *, size_t *, size_t *, YLoc);
void y_native_link(Y *, YFunction *);
void y_native_link_all(Y *);
YValue y_native_call(Y *, YFunction *, YVec, YLoc);
void y_native_close(Y *);
void y_collect(Y *, bool);
YText y_display(Y *, YValue);
bool y_equal(Y *, YValue, YValue);
int y_match(YType *, YType *);
int y_cli(int, char **);
#endif
