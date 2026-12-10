#ifndef YY42_H
#define YY42_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <setjmp.h>
#include <string.h>
#include "y1_runtime.h"

typedef struct Y Y;
typedef struct YAnalysis YAnalysis;
typedef struct YType YType;
typedef struct YNode YNode;
typedef struct YEnv YEnv;
typedef struct YEachFrame YEachFrame;
typedef struct YCell YCell;
typedef struct YCPacked YCPacked;
typedef struct YCNumber YCNumber;
typedef struct YFunction YFunction;
typedef struct YAggregate YAggregate;
typedef struct YBuiltin YBuiltin;
typedef struct YScalarPlan YScalarPlan;
typedef struct YFlow YFlow;
typedef struct YCallArguments YCallArguments;
typedef struct {
    uint64_t device, file;
    bool valid;
} YFileIdentity;
typedef struct {
    const char *file;
    YEnv *scope;
    YNode *tree;
    int phase;
    bool executed;
    YFileIdentity identity;
} YModule;
typedef struct {
    const char *file;
    int line, column;
} YLoc;
typedef Y1Int YInt;
typedef Y1Status (*YNumberUnary)(Y1Context *, double, double *);
typedef Y1Status (*YNumberBinary)(Y1Context *, double, double, double *);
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
    YType *type;
    unsigned char *data;
    unsigned char local[32];
    YAggregate *storage;
    size_t index;
    uint64_t generation;
};
static inline bool y_number_type(YType *type) {
    return type && (type->kind == Y_BOOL || type->kind == Y_FLOAT ||
                    (type->kind == Y_INT && type->bits <= 32));
}
static inline bool y_value_type(YType *type) {
    return type && (type->kind == Y_INT || type->kind == Y_FLOAT ||
                    type->kind == Y_BOOL || type->kind == Y_CHAR);
}
struct YCallArguments {
    YVec arguments;
    YValue *values;
    YCell *cells;
    size_t capacity;
};
/* Keep the register-sized cache synchronized at every generic cell write. */
void y_cell_set(Y *, YCell *, YValue);
YValue y_cell_value(YCell *);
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
    YType *element;
    unsigned char *data;
    size_t element_size, offset;
    YVec views;
    uint64_t *generations;
    size_t *strides;
};
size_t y_storage_size(YType *);
YValue y_item_value(YAggregate *, size_t);
YCell *y_item(Y *, YAggregate *, size_t);
YCell *y_position(Y *, YNode *, YAggregate *, size_t);
YCell *y_array_borrow(YAggregate *, size_t, YCell *);
YCell *y_saved_location(Y *, YNode *, YCell *);
bool y_cell_alive(YCell *);
void y_item_set(Y *, YAggregate *, size_t, YValue);
void y_array_init(Y *, YAggregate *, YType *, size_t);
void y_array_layout(Y *, YAggregate *);
YAggregate *y_array_view(Y *, YAggregate *, size_t, size_t);
YValue y_array_pop(Y *, YAggregate *, YLoc);
bool y_storage_alive(YAggregate *);
/* Typed accessors shared by the interpreter and generated C. */
static inline unsigned char *y_array_data(YAggregate *a) {
    return a->borrow_source ? y_array_data(a->borrow_source) + a->offset * a->element_size : a->data;
}
static inline int64_t y_cell_integer(YCell *);
static inline void y_cell_scalar(YCell *, int64_t);
static inline unsigned char *y_cell_bytes(YCell *c) { return c->storage ? y_array_data(c->storage)+c->index*c->storage->element_size : c->data; }
static inline double y_cell_real(YCell *c) {
    unsigned char *p=y_cell_bytes(c);
    if(c->type->bits==32){float f;memcpy(&f,p,4);return f;}
    double f;memcpy(&f,p,8);return f;
}
static inline YAggregate *y_cell_aggregate(YCell *c) { YAggregate *a;memcpy(&a,y_cell_bytes(c),sizeof(a));return a; }
static inline int64_t y_item_integer(YAggregate *a, size_t i) {
    if(!a->element)return y_cell_integer(a->items[i]);
    const unsigned char *p=y_array_data(a)+i*a->element_size;
    uint64_t bits=0;
    switch(a->element_size){
    case 1:bits=*p;break;
    case 2:{uint16_t x;memcpy(&x,p,2);bits=x;break;}
    case 4:{uint32_t x;memcpy(&x,p,4);bits=x;break;}
    default:memcpy(&bits,p,8);break;
    }
    if(a->element->kind==Y_INT && a->element->sign && a->element_size<8 && (p[a->element_size-1]&128))
        bits|=UINT64_MAX<<(a->element_size*8);
    int64_t out;memcpy(&out,&bits,sizeof(out));return out;
}
static inline double y_item_real(YAggregate *a, size_t i) {
    const unsigned char *p=y_array_data(a)+i*a->element_size;
    if(a->element->bits==32){float f;memcpy(&f,p,4);return f;}
    double f;memcpy(&f,p,8);return f;
}
static inline int64_t y_cell_integer(YCell *c) {
    return c->storage && !c->scalar_dirty ? y_item_integer(c->storage,c->index) : c->scalar;
}
static inline void y_item_integer_set(YAggregate *a, size_t i, int64_t value) {
    if(!a->element){y_cell_scalar(a->items[i],value);return;}
    unsigned char *p=y_array_data(a)+i*a->element_size;
    switch(a->element_size){
    case 1:*p=(unsigned char)value;break;
    case 2:{uint16_t x=(uint16_t)value;memcpy(p,&x,2);break;}
    case 4:{uint32_t x=(uint32_t)value;memcpy(p,&x,4);break;}
    case 8:memcpy(p,&value,8);break;
    default:for(size_t j=0;j<a->element_size;++j)p[j]=j<8?(unsigned char)((uint64_t)value>>(j*8)):(value<0?255:0);break;
    }
    if(a->items && a->items[i])a->items[i]->scalar=value;
}
static inline void y_cell_scalar(YCell *c, int64_t value) {
    unsigned char *p=y_cell_bytes(c); c->scalar=value;
    if(c->type->kind==Y_BOOL){*p=value!=0;return;}
    uint64_t bits=(uint64_t)value;
    size_t size=(size_t)c->type->bits/8;
    switch(size){
    case 1:*p=(unsigned char)bits;break;
    case 2:{uint16_t x=(uint16_t)bits;memcpy(p,&x,2);break;}
    case 4:{uint32_t x=(uint32_t)bits;memcpy(p,&x,4);break;}
    case 8:memcpy(p,&bits,8);break;
    default:for(size_t i=0;i<size;++i)p[i]=i<8?(unsigned char)(bits>>(i*8)):(value<0?255:0);break;
    }
}
static inline void y_cell_number(YCell *c, double value) {
    if(c->type->kind!=Y_FLOAT){y_cell_scalar(c,(int64_t)value);return;}
    unsigned char *p=y_cell_bytes(c);
    if(c->type->bits==32){float f=(float)value;memcpy(p,&f,4);}else memcpy(p,&value,8);
}
static inline void y_item_number_set(YAggregate *a,size_t i,double value) {
    if(a->element->kind!=Y_FLOAT){y_item_integer_set(a,i,(int64_t)value);return;}
    unsigned char *p=y_array_data(a)+i*a->element_size;
    if(a->element->bits==32){float f=(float)value;memcpy(p,&f,4);}else memcpy(p,&value,8);
}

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
typedef struct {
    YToken *data;
    size_t size, capacity;
} YTokenList;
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
    unsigned char numeric_mode, numeric_statement;
    YNumberUnary number_unary;
    YNumberBinary number_binary;
    bool prepared, fixed_index, numeric_region;
    size_t fixed_offset;
    YScalarPlan *scalar_plan;
    void *region_plan;
    YFunction *function;
    YEnv *module;
    bool readonly, is_class, location, writable, fallback, copy_arg, readonly_path, ref_each;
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
    unsigned char numeric_leaf;
    void *numeric_plan;
    unsigned char value_frame;
    YEnv *available_frames;
    YLoc loc;
    void *native_call;
};
typedef struct {
    const char *name;
    YType *type;
    YValue *constant;
    YCell *cell;
    YVec functions;
    YNode *initial;
    bool readonly, is_type, initialized, borrowed, each_local;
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
    size_t scalar_storage_capacity, scalar_dense_capacity;
    YCPacked *scalar_packed;
    YCNumber *scalar_numbers;
    int64_t *scalar_dense, **scalar_dense_locations;
    YEnv *available_next;
    YCell *value_cells;
    YValue *return_values;
    void **return_slots;
    void *numeric_execution;
};
struct YFlow {
    int flow;
    YVec values;
    YCell *position;
};
struct Y {
    Y1Context *runtime;
    void *native;
    YTokenList tokens;
    char *lex_source;
    YVec types, modules, builtins, functions, objects, frames, temporaries;
    YVec temporary_storage;
    YVec argument_frames;
    size_t argument_depth;
    size_t cursor;
    YEnv *prelude, *current, *globals;
    YEachFrame *each;
    YFunction *active;
    YType *boolean_type;
    YCell *receiver;
    YCell *returned_position;
    YNode *saved_location_node;
    YCell *saved_location_cell;
    size_t saved_location_depth;
    YVec results;
    YValue host_results[8];
    void *host_result_slots[8];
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
    YAnalysis *analysis;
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
YInt y_case_constant(Y *, YNode *);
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
YCell *y_local_cell(Y *, YBinding *, YValue, bool);
void y_flow_append(Y *, YFlow *, YValue);
YCallArguments *y_arguments_begin(Y *, size_t);
void y_arguments_end(Y *);
void y_hold_value(Y *, YValue);
YCell *y_locate(Y *, YNode *);
YValue y_eval(Y *, YNode *);
YFlow y_exec(Y *, YNode *);
YValue y_call(Y *, YFunction *, YVec, YCell *, YLoc);
YValue y_method_value(Y *, YFunction *, YCell *, YLoc);
bool y_readonly_location(YCell *);
bool y_same_receiver_position(YCell *, YCell *);
YCell *y_const_location(Y *, YCell *, bool, YLoc);
bool y_function_exported(YFunction *);
bool y_type_exported(YType *);
void y_append(Y *, YAggregate *, YValue);
void y_write(Y *, YCell *, YValue, YLoc);
void y_invalidate(Y *, YValue);
void y_check_traversal_edit(Y *, YAggregate *, YLoc);
YFlow y_each(Y *, YNode *);
void y_end_storage(Y *, YAggregate *);
void y_layout(Y *, YType *, size_t *, size_t *, YLoc);
void y_native_link(Y *, YFunction *);
void y_native_link_all(Y *);
YValue y_native_call(Y *, YFunction *, YVec, YLoc);
void y_native_close(Y *);
void y_collect(Y *, bool);
void y_collect_step(Y *);
YText y_display(Y *, YValue);
bool y_equal(Y *, YValue, YValue);
int y_match(YType *, YType *);
int y_cli(int, char **);
#endif
