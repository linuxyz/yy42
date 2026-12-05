#ifndef YY_TYPE_H
#define YY_TYPE_H

#include "common.h"
#include "intv.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct Type Type;
typedef struct Expr Expr;
typedef struct Stmt Stmt;
typedef struct Module Module;
typedef struct FnSymbol FnSymbol;
typedef struct Obj Obj;
typedef struct ClassObj ClassObj;

typedef enum TypeKind {
    TY_NONE = 0,
    TY_I8,
    TY_I16,
    TY_I32,
    TY_I64,
    TY_I128,
    TY_I256,
    TY_U8,
    TY_U16,
    TY_U32,
    TY_U64,
    TY_U128,
    TY_U256,
    TY_F32,
    TY_F64,
    TY_BOOL,
    TY_CHAR,
    TY_STR,
    TY_ARRAY,
    TY_STRUCT,
    TY_CLASS,
    TY_FN,
    TY_MODULE
} TypeKind;

typedef struct Val {
    Type *type;
    union {
        IntV i;
        float f32;
        double f64;
        bool b;
        int32_t ch; /* -1 is the empty char */
        Obj *obj;
        ClassObj *cls;
        FnSymbol *fn;
        Module *mod;
    } u;
} Val;

typedef struct Field {
    const char *name;
    Type *type;
    Expr *def_expr;
    SrcPos pos;
    int index;
} Field;

typedef struct Param {
    const char *name;
    Type *type;
    bool is_const;
    bool is_discard;
    Expr *def_expr;
    SrcPos pos;
} Param;

typedef enum SymKind {
    SY_VAR = 1,
    SY_FN,
    SY_TYPE,
    SY_MOD,
    SY_LOCAL
} SymKind;

typedef struct Symbol {
    const char *name;
    SymKind kind;
    Type *type;
    FnSymbol *fn;
    Module *mod_ref;
    Expr *init;
    bool is_const;
    bool is_export;
    bool write_through;
    bool is_param;
    bool bound;
    Val val;
    SrcPos pos;
    int slot;
    int seq;
} Symbol;

struct FnSymbol {
    const char *name;
    Param *params;
    int nparams;
    int nrequired;
    Type **results;
    int nresults;
    bool result_written;
    Stmt *body;
    Type *owner;
    bool is_method;
    bool is_dtor;
    bool is_extern;
    int builtin; /* 1 in, 2 out str, 3 out i32, 4 err str, 5 err i32 */
    bool mutates;
    Module *home;
    int seq;
    SrcPos pos;
    bool is_export;
    Symbol **locals;
    int nlocals;
    Type *as_type;
    bool body_ok;
};

struct Type {
    TypeKind kind;
    const char *name;
    Type *elem;
    int32_t dims[8];
    int rank;
    bool dynamic;
    bool is_rect;
    bool unsized_rect;
    bool runtime_shape;
    Field *fields;
    int nfields;
    FnSymbol **methods;
    int nmethods;
    FnSymbol *dtor;
    Type **fn_params;
    int nfn_params;
    Type **fn_results;
    int nfn_results;
    Module *home;
    Type *parent;
    Type **nested;
    int nnested;
    bool incomplete;
    bool layout_done;
    bool size_ok;
    uint64_t size;
    uint64_t align_;
    int seq;
    SrcPos pos;
};

typedef enum ExprKind {
    EX_INT,
    EX_FLOAT,
    EX_BOOL,
    EX_CHAR,
    EX_STR,
    EX_NIL,
    EX_NAME,
    EX_DOLLAR,
    EX_UNARY,
    EX_BINARY,
    EX_TERNARY,
    EX_CALL,
    EX_INDEX,
    EX_FIELD,
    EX_ARRAY,
    EX_STRUCT,
    EX_NEW,
    EX_CAST,
    EX_SIZEOF,
    EX_STAR,
    EX_THIS
} ExprKind;

typedef struct AstType AstType;

struct AstType {
    SrcPos pos;
    int kind; /* 1 name, 2 builtin, 3 array, 4 fn, 5 paren */
    TypeKind builtin;
    const char **qname;
    int nqname;
    AstType *elem;
    Expr **dim_exprs; /* NULL entry = omitted length */
    int ndim;
    bool rect;
    bool unsized_rect;
    int unsized_rank; /* number of dimensions; T[,] => 2 */
    AstType **fn_params;
    int nfn_params;
    AstType **fn_results;
    int nfn_results;
};

struct Expr {
    ExprKind kind;
    SrcPos pos;
    int seq;
    Type *type;
    Symbol *sym;
    FnSymbol *fn;
    FnSymbol **ov;
    int nov;
    int local_slot;
    bool is_local;
    bool is_global;
    bool bare_field;
    int field_index;
    bool is_lvalue;
    bool lv_const;
    Module *mod_ref;
    int chain[8];
    int nchain;
    const char *text;
    size_t text_len;
    int int_base;
    bool lit_f32;
    bool lit_f64;
    bool bool_val;
    int32_t char_val;
    bool dollar_count;
    bool dollar_big;
    uint64_t dollar_u;
    int op;
    Expr *a, *b, *c;
    Expr **list;
    int nlist;
    Expr **args;
    bool *stars;
    int nargs;
    const char **init_names;
    Expr **init_exprs;
    int ninits;
    const char **qname;
    int nqname;
    AstType *atype;
    Type *cast_to;
    bool dim_query;
    int dim_commas;
    bool multi_ok;
};

typedef struct CaseArm {
    Expr **vals;
    int nvals;
    Stmt **body;
    int nbody;
    bool is_default;
    SrcPos pos;
} CaseArm;

typedef struct AstParam {
    AstType *type;
    const char *name;
    bool is_const;
    bool is_discard;
    Expr *def_expr;
    SrcPos pos;
} AstParam;

typedef enum StmtKind {
    ST_BLOCK,
    ST_VAR,
    ST_FN,
    ST_STRUCT,
    ST_CLASS,
    ST_USING,
    ST_IMPORT,
    ST_EXTERN,
    ST_EXPR,
    ST_ASSIGN,
    ST_IF,
    ST_WHILE,
    ST_FOR,
    ST_SWITCH,
    ST_RETURN,
    ST_BREAK,
    ST_CONTINUE,
    ST_EMPTY,
    ST_FIELD,
    ST_DTOR
} StmtKind;

struct Stmt {
    StmtKind kind;
    SrcPos pos;
    int seq;
    Stmt **body;
    int nbody;
    const char *name;
    AstType *atype;
    Type *type;
    Expr *init;
    bool is_const;
    Symbol *sym;
    int local_slot;
    bool write_through;
    Expr **lhs;
    int nlhs;
    Expr **rhs;
    int nrhs;
    int aop; /* 0 = '=', else TK_* of the operator (PLUS, ...) */
    Expr *cond;
    Stmt *then_br;
    Stmt *else_br;
    Stmt *for_init;
    Expr *for_cond;
    Stmt *for_step;
    bool for_in;
    bool for_in_decl;
    bool for_in_discard;
    const char *for_name;
    AstType *for_atype;
    Type *for_ty;
    Expr *for_iter;
    int for_slot;
    Expr *sw_expr;
    CaseArm *cases;
    int ncases;
    Expr **rets;
    int nrets;
    const char *imp_path;
    bool imp_rel;
    const char *imp_as;
    Module *imp_mod;
    AstParam *params;
    int nparams;
    AstType **result_atypes;
    int nresults;
    bool result_written;
    FnSymbol *fnsym;
    Type *decl_type;
    bool is_extern_item;
};

struct Module {
    const char *name;
    const char *path;
    const char *abs_path;
    bool is_system;
    bool is_y1;
    bool loading;
    bool sema_started;
    bool sema_done;
    bool exec_done;
    Stmt **stmts;
    int nstmts;
    Symbol **syms;
    int nsyms;
    int symcap;
    FnSymbol **fns;
    int nfns;
    Type **owned_types;
    int nowned;
    Arena arena;
    Diag diag;
    int seq_counter;
};

int type_bits(TypeKind k);
bool type_is_signed(TypeKind k);
bool type_is_int(TypeKind k);
bool type_is_float(TypeKind k);
bool type_is_numeric(TypeKind k);
bool type_is_composite(const Type *t);
bool type_eq(const Type *a, const Type *b);
Type *type_canon(Type *t);
const char *type_kind_name(TypeKind k);
int type_rank_fixed(const Type *t);

void type_init_builtins(void);
Type *type_builtin(TypeKind k);
Type *type_new(Module *m, TypeKind k);

bool type_sizeof(Type *t, uint64_t *out_size);

#endif
