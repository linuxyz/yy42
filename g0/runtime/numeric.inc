/* Checked, allocation-free evaluation of finite floats and <=32-bit integers.
   Leaf calls own only numeric values: no location can escape their stack slots.
   All other functions retain the ordinary VM's ownership/location machinery. */
#ifndef Y1_AOT_ONLY
enum { NUMBER_SLOTS = 64 };
typedef struct {
    YFunction *function;
    uint64_t initialized;
    double slots[NUMBER_SLOTS];
    double result;
} NumberFrame;
static void *number_compile(Y *, YFunction *);
static double number_call_plan(Y *, YNode *, NumberFrame *);

static bool number_type(YType *t) {
    return y_number_type(t);
}
static bool number_tree(Y *, YNode *);
static bool number_statements(Y *, YNode *);
static bool number_leaf(Y *y, YFunction *f) {
    if (!f) return false;
    if (f->numeric_leaf) return f->numeric_leaf == 2;
    /* Mark before walking so recursive call graphs cannot certify themselves. */
    f->numeric_leaf = 1;
    if (f->builtin || f->external || f->owner || f->returns_position ||
        !f->scope || !f->body || f->results.size != 1 ||
        !number_type(f->results.data[0]) || f->scope->bindings.size > NUMBER_SLOTS ||
        f->params.size > NUMBER_SLOTS) return false;
    for (size_t i = 0; i < f->params.size; ++i)
        if (!number_type(((YParam *)f->params.data[i])->type)) return false;
    /* Calls are excluded even to another numeric function: leaf frames never
       export positions, retain a caller environment, or run external effects. */
    if (!number_statements(y, f->body)) return false;
    f->numeric_leaf = 2;
    f->numeric_plan = number_compile(y, f);
    return true;
}
static bool number_tree(Y *y, YNode *n) {
    if (!n || !number_type(n->type)) return false;
    if (n->numeric_mode) return n->numeric_mode == 2;
    bool ok = false;
    switch (n->kind) {
    case YN_LITERAL:
        ok = n->token.kind == YT_NUMBER || n->type->kind == Y_BOOL;
        if (ok && n->token.kind == YT_NUMBER && !n->literal_value) {
            n->literal_value = y_alloc(y, sizeof(*n->literal_value));
            *n->literal_value = y_number(y, n->token);
        }
        break;
    case YN_NAME: ok = scalar_name(n); break;
    case YN_INDEX:
        ok = scalar_name(n->a) && n->a->type->kind == Y_ARRAY &&
             n->body.size == n->a->type->rank;
        for (size_t i = 0; ok && i < n->body.size; ++i)
            ok = scalar_tree(y, n->body.data[i]);
        break;
    case YN_MEMBER: ok = scalar_tree(y, n); break; /* array length */
    case YN_UNARY: ok = number_tree(y, n->a); break;
    case YN_BINARY:
        n->fast_opcode = scalar_opcode(n->op);
        ok = !n->rhs_field && n->fast_opcode && number_tree(y, n->a) && number_tree(y, n->b);
        break;
    case YN_CONDITIONAL:
        ok = number_tree(y, n->a) && number_tree(y, n->b) && number_tree(y, n->c);
        break;
    case YN_CALL:
        if (n->op && !strcmp(n->op, "cast")) {
            ok = n->body.size == 1 && number_tree(y, n->body.data[0]);
        } else if(n->function && n->function->builtin && n->a->kind==YN_NAME && n->a->binding &&
                  ((YBinding *)n->a->binding)->functions.size &&
                  n->body.size==n->function->params.size) {
            n->number_unary=y_builtin_number_unary(n->function->builtin);
            n->number_binary=y_builtin_number_binary(n->function->builtin);
            ok=(n->number_unary && n->body.size==1) || (n->number_binary && n->body.size==2);
            for(size_t i=0;ok && i<n->body.size;++i)
                ok=(!n->argument_fields || !n->argument_fields[i]) && number_tree(y,n->body.data[i]);
        } else if (n->function && n->a->kind == YN_NAME &&
                   n->a->binding && ((YBinding *)n->a->binding)->functions.size &&
                   n->body.size == n->function->params.size && number_leaf(y, n->function)) {
            ok = true;
            for (size_t i = 0; ok && i < n->body.size; ++i)
                ok = (!n->argument_fields || !n->argument_fields[i]) && number_tree(y, n->body.data[i]);
        }
        break;
    default: break;
    }
    n->numeric_mode = ok ? 2 : 1;
    return ok;
}
static bool number_leaf_tree(Y *y, YNode *n) {
    if (!number_tree(y, n)) return false;
    if (n->kind == YN_CALL && (!n->op || strcmp(n->op, "cast"))) return false;
    if (n->kind != YN_CALL && n->a && !number_leaf_tree(y, n->a)) {
        /* Array names have array type; indexing/len are ordinary guarded reads. */
        if (n->kind != YN_INDEX && n->kind != YN_MEMBER) return false;
    }
    if (n->b && !number_leaf_tree(y, n->b)) return false;
    if (n->c && !number_leaf_tree(y, n->c)) return false;
    for (size_t i = 0; i < n->body.size; ++i)
        if (!number_leaf_tree(y, n->body.data[i])) return false;
    return true;
}
/* A region may call typed math, but cannot invoke user code, resize/rebind
   aggregate storage or export a position. Cache identities, never raw data
   pointers, so ordinary indexed writes remain visible through aliases. */
static bool number_region_expression(YNode *n) {
    if(!n)return true;
    if(n->numeric_mode!=2)return false;
    if(n->kind==YN_CALL && !n->number_unary && !n->number_binary &&
       (!n->op || strcmp(n->op,"cast")))return false;
    if(n->kind!=YN_CALL && n->kind!=YN_INDEX && n->kind!=YN_MEMBER &&
       !number_region_expression(n->a))return false;
    if(!number_region_expression(n->b) || !number_region_expression(n->c))return false;
    for(size_t i=0;i<n->body.size;++i)
        if(!number_region_expression(n->body.data[i]))return false;
    return true;
}
static bool number_region_statement(YNode *n) {
    if(!n)return true;
    switch(n->kind) {
    case YN_EMPTY:case YN_BREAK:case YN_CONTINUE:return true;
    case YN_BLOCK:
        for(size_t i=0;i<n->body.size;++i)
            if(!((YNode *)n->body.data[i])->numeric_region)return false;
        return true;
    case YN_VARIABLE:
        return number_type(n->type) && number_region_expression(n->a);
    case YN_ASSIGN:
        return n->left.size==1 && n->right.size==1 &&
               number_region_expression(n->left.data[0]) &&
               number_region_expression(n->right.data[0]);
    case YN_IF:
        return number_region_expression(n->a) &&
               (!n->first || n->first->numeric_region) && (!n->second || n->second->numeric_region);
    case YN_WHILE:
        return number_region_expression(n->a) && (!n->first || n->first->numeric_region);
    case YN_FOR:
        return number_region_expression(n->a) &&
               (!n->first || n->first->numeric_region) &&
               (!n->second || n->second->numeric_region) &&
               (!n->third || n->third->numeric_region);
    default:return false;
    }
}
static bool number_statements(Y *y, YNode *n) {
    if (!n) return true;
    if (n->numeric_statement) return n->numeric_statement == 2;
    bool ok = false;
    switch (n->kind) {
    case YN_EMPTY: case YN_BREAK: case YN_CONTINUE: ok = true; break;
    case YN_BLOCK:
        ok = true;
        for (size_t i = 0; ok && i < n->body.size; ++i)
            ok = number_statements(y, n->body.data[i]);
        break;
    case YN_VARIABLE:
        ok = n->binding && !((YBinding *)n->binding)->scope->owner &&
             number_type(n->type) && (!n->a || number_leaf_tree(y, n->a));
        break;
    case YN_ASSIGN:
        if (n->left.size == 1 && n->right.size == 1) {
            YNode *at = n->left.data[0];
            ok = (scalar_name(at) || at->kind == YN_INDEX) &&
                 number_leaf_tree(y, at) && number_leaf_tree(y, n->right.data[0]);
            if (ok && strcmp(n->op, "=")) {
                char op[4] = {0}; size_t size = strlen(n->op);
                memcpy(op, n->op, size - 1); n->fast_opcode = scalar_opcode(op);
                ok = n->fast_opcode != FS_NONE;
            }
        }
        break;
    case YN_IF:
        ok = number_leaf_tree(y, n->a) && number_statements(y, n->first) && number_statements(y, n->second);
        break;
    case YN_WHILE:
        ok = number_leaf_tree(y, n->a) && number_statements(y, n->first); break;
    case YN_FOR:
        ok = (!n->a || number_leaf_tree(y, n->a)) && number_statements(y, n->first) &&
             number_statements(y, n->second) && number_statements(y, n->third); break;
    case YN_RETURN: ok = n->right.size == 1 && number_leaf_tree(y, n->right.data[0]); break;
    default: break;
    }
    n->numeric_statement = ok ? 2 : 1;
    return ok;
}
static double number_get(Y *y, YCell *c, YLoc loc) {
    c = scalar_cell(y, c, false, loc);
    if (c->type->kind == Y_FLOAT) return y_cell_real(c);
    
    return (double)y_cell_integer(c);
}
static YValue number_value(double x, YType *t) {
    YValue out = {0}; out.type = t;
    if (t->kind == Y_FLOAT) out.real = x == 0 ? 0 : x;
    else if (t->kind == Y_BOOL) out.boolean = x != 0;
    else { out.integer.negative = x < 0; out.integer.words[0] = (uint32_t)(x < 0 ? -x : x); }
    return out;
}
/* Numeric slots keep their type and inactive payload fields across writes.
   Resolve/check the saved location at commit, then update only its payload. */
static void number_store(Y *y, YCell *cell, double x, YType *type, YLoc loc) {
    cell = scalar_cell(y, cell, true, loc);
    if (cell->type != type || !number_type(type)) {
        y_write(y, cell, number_value(x, type), loc); return;
    }
    y_cell_number(cell,x == 0 ? 0 : x);
}
static double number_convert(Y *y, double x, YType *from, YType *to, YLoc loc) {
    if (to->kind == Y_FLOAT) {
        double result = to->bits == 32 ? (double)(float)x : x;
        if (!isfinite(result)) y_fail(y, loc, "non-finite float conversion");
        if (from->kind == Y_INT && result != x) y_fail(y, loc, "inexact integer to float conversion");
        return result == 0 ? 0 : result;
    }
    if (to->kind == Y_BOOL) return x != 0;
    if (from->kind == Y_FLOAT) x = trunc(x);
    double maximum = to->sign ? (double)((INT64_C(1) << (to->bits - 1)) - 1) :
                               (double)((UINT64_C(1) << to->bits) - 1);
    double minimum = to->sign ? -(double)(INT64_C(1) << (to->bits - 1)) : 0;
    if (!isfinite(x) || x < minimum || x > maximum)
        y_fail(y, loc, "integer overflow or conversion outside target range");
    return x == 0 ? 0 : x;
}
static double number_op(Y *y, unsigned char op, double x, double z, YType *type, YLoc loc) {
    switch (op) {
    case FS_EQ: return x == z; case FS_NE: return x != z;
    case FS_LT: return x < z; case FS_LE: return x <= z;
    case FS_GT: return x > z; case FS_GE: return x >= z;
    default: break;
    }
    if (type->kind == Y_INT) return (double)scalar_operation(y, op, (int64_t)x, (int64_t)z, type, loc);
    if (op == FS_DIV && z == 0) y_fail(y, loc, "division by zero");
    double result = op == FS_ADD ? x + z : op == FS_SUB ? x - z : op == FS_MUL ? x * z : x / z;
    if (type->bits == 32) result = (double)(float)result;
    if (!isfinite(result)) y_fail(y, loc, "non-finite arithmetic result");
    return result == 0 ? 0 : result;
}
static bool number_local(NumberFrame *f, YNode *n) {
    return f && n->binding && ((YBinding *)n->binding)->scope == f->function->scope;
}
static double number_eval(Y *, YNode *, NumberFrame *);
static int number_execute(Y *, YNode *, NumberFrame *);
static YCell *number_element(Y *y, YNode *n, NumberFrame *f) {
    if (!f) return scalar_element(y, n);
    YAggregate *array = scalar_array(y, n->a, n->token.loc);
    size_t offset = 0, stride = array->size;
    for (size_t i = 0; i < n->body.size; ++i) {
        int64_t index = (int64_t)number_eval(y, n->body.data[i], f), length = array->shape[i];
        if (index < 0) index += length;
        if (index < 0 || index >= length) y_fail(y, n->token.loc, "array index out of bounds");
        stride = array->rank==1 ? 1 : array->strides[i];
        offset += (size_t)index * stride;
    }
    return y_item(y,array,offset);
}
static double number_call(Y *y, YNode *n, NumberFrame *caller) {
    YFunction *fn = n->function;
    if (fn->numeric_plan && y->step_limit == UINT64_MAX && !y->objects.size)
        return number_call_plan(y, n, caller);
    NumberFrame f; f.function = fn; f.initialized = 0;
    /* Arguments, including all their effects, precede function entry. */
    for (size_t i = 0; i < fn->params.size; ++i) {
        YParam *p = fn->params.data[i]; YNode *arg = n->body.data[i];
        double value = number_eval(y, arg, caller);
        if (arg->type != p->type) value = number_convert(y, value, arg->type, p->type, n->token.loc);
        if (!strcmp(p->name, "_")) continue;
        YBinding *b = y_find(fn->scope, p->name);
        f.slots[b->slot_index] = value; f.initialized |= UINT64_C(1) << b->slot_index;
    }
    if (y->depth++ >= 256) y_fail(y, n->token.loc, "call stack exhausted");
    if (number_execute(y, fn->body, &f) != 1) y_fail(y, n->token.loc, "value-returning function fell through");
    --y->depth;
    return f.result;
}
static double number_eval(Y *y, YNode *n, NumberFrame *f) {
    YLoc loc = n->token.loc;
    switch (n->kind) {
    case YN_LITERAL:
        if (n->type->kind == Y_BOOL) return !strcmp(n->token.text.data, "true");
        return n->type->kind == Y_FLOAT ? n->literal_value->real : (double)narrow_value(n->literal_value);
    case YN_NAME:
        if (number_local(f, n)) {
            size_t slot = ((YBinding *)n->binding)->slot_index;
            if (!(f->initialized & (UINT64_C(1) << slot))) y_fail(y, loc, "variable not bound: %s", n->name);
            return f->slots[slot];
        }
        return number_get(y, scalar_binding(y, n)->cell, loc);
    case YN_INDEX:
        if(!f){YAggregate *a=scalar_array(y,n->a,loc);size_t i=scalar_offset(y,n,a);
            return n->type->kind==Y_FLOAT?y_item_real(a,i):(double)y_item_integer(a,i);}
        return number_get(y, number_element(y, n, f), loc);
    case YN_MEMBER: return (double)scalar_array(y, n->a, loc)->size;
    case YN_CALL:
        if (n->op && !strcmp(n->op, "cast")) {
            YNode *arg = n->body.data[0];
            return number_convert(y, number_eval(y, arg, f), arg->type, n->type, loc);
        }
        if(n->number_unary || n->number_binary) {
            double x=number_eval(y,n->body.data[0],f),z=0,result;
            if(n->number_binary)z=number_eval(y,n->body.data[1],f);
            if(y->depth++>=256)y_fail(y,loc,"call stack exhausted");
            Y1Status status=n->number_unary?n->number_unary(y_runtime(y),x,&result):n->number_binary(y_runtime(y),x,z,&result);
            y_runtime_check(y,status,loc);--y->depth;
            return result;
        }
        return number_call(y, n, f);
    case YN_CONDITIONAL: {
        YNode *branch = number_eval(y, n->a, f) ? n->b : n->c;
        return number_convert(y, number_eval(y, branch, f), branch->type, n->type, loc);
    }
    case YN_UNARY: {
        double x = number_eval(y, n->a, f);
        if (n->op[0] == '!') return !x;
        if (n->op[0] == '-') return number_convert(y, -x, n->type, n->type, loc);
        if (n->op[0] == '~') return (double)(n->type->sign ? -1 - (int64_t)x :
                                        ((INT64_C(1) << n->type->bits) - 1) ^ (int64_t)x);
        return x;
    }
    case YN_BINARY: {
        double x = number_eval(y, n->a, f);
        if (n->fast_opcode == FS_LAND) return x && number_eval(y, n->b, f);
        if (n->fast_opcode == FS_LOR) return x || number_eval(y, n->b, f);
        double z = number_eval(y, n->b, f);
        return number_op(y, n->fast_opcode, x, z, n->type, loc);
    }
    default: y_fail(y, loc, "invalid numeric expression");
    }
}
static int number_execute(Y *y, YNode *n, NumberFrame *f) {
    if (!n) return 0;
    bool track = y->step_limit != UINT64_MAX || y->objects.size;
    if (track) scalar_tick(y, n);
    YLoc loc = n->token.loc;
    switch (n->kind) {
    case YN_EMPTY: return 0; case YN_BREAK: return 2; case YN_CONTINUE: return 3;
    case YN_BLOCK:
        for (size_t i = 0; i < n->body.size; ++i) {
            int flow = number_execute(y, n->body.data[i], f); if (flow) return flow;
        }
        return 0;
    case YN_VARIABLE: {
        YBinding *b = n->binding;
        double x = n->a ? number_convert(y, number_eval(y, n->a, f), n->a->type, n->type, loc) : 0;
        f->slots[b->slot_index] = x; f->initialized |= UINT64_C(1) << b->slot_index; return 0;
    }
    case YN_ASSIGN: {
        YNode *at = n->left.data[0]; bool local = number_local(f, at);
        YCell *cell = NULL; size_t slot = 0;
        if (local) {
            slot = ((YBinding *)at->binding)->slot_index;
            if (!(f->initialized & (UINT64_C(1) << slot))) y_fail(y, loc, "variable not bound: %s", at->name);
        } else cell = scalar_cell(y, at->kind == YN_INDEX ? number_element(y, at, f) : binding(y, at)->cell, true, loc);
        bool compound = strcmp(n->op, "=") != 0;
        double old = compound ? (local ? f->slots[slot] : number_get(y, cell, loc)) : 0;
        YNode *rhs = n->right.data[0]; double x = number_eval(y, rhs, f);
        if (compound) x = number_op(y, n->fast_opcode, old, x, n->syntax ? n->syntax : at->type, loc);
        x = number_convert(y, x, compound && n->syntax ? n->syntax : rhs->type, at->type, loc);
        if (local) f->slots[slot] = x;
        else number_store(y, cell, x, at->type, loc);
        return 0;
    }
    case YN_IF: return number_execute(y, number_eval(y, n->a, f) ? n->first : n->second, f);
    case YN_WHILE: case YN_FOR:
        if (n->kind == YN_FOR) number_execute(y, n->first, f);
        while (!n->a || number_eval(y, n->a, f)) {
            if (track && ++y->steps > y->step_limit) y_fail(y, loc, "execution step limit exceeded");
            int flow = number_execute(y, n->kind == YN_FOR ? n->second : n->first, f);
            if (flow == 1) return flow; if (flow == 2) break;
            if (n->kind == YN_FOR) number_execute(y, n->third, f);
        }
        return 0;
    case YN_RETURN: {
        YNode *value = n->right.data[0];
        f->result = number_convert(y, number_eval(y, value, f), value->type, f->function->results.data[0], loc);
        return 1;
    }
    default: y_fail(y, loc, "invalid numeric statement");
    }
}
#include "number_plan.inc"
#endif
