#include "yy42.h"
#include "builtins.h"
#include "y1_aot.h"
#include <string.h>
#include <stdlib.h>
#include <math.h>
void Y1_AOT_ABI_LINK(void) {}

struct YEachFrame {
    YEachFrame *parent;
    YAggregate *array;
    YBinding *ref_key, *view_key;
    YBinding ref, view;
};

static YBinding *binding(Y *y, YNode *n) {
    if (n->kind == YN_MEMBER)
        return n->binding;
    YBinding *resolved = n->binding;
    if (resolved) {
        if (resolved->each_local) {
            for (YEachFrame *loop = y->each; loop; loop = loop->parent) {
                if (loop->ref_key == resolved) return &loop->ref;
                if (loop->view_key == resolved) return &loop->view;
            }
            y_fail(y, n->token.loc, "inactive foreach binding");
        }
        /* Frames clone their checked declaration scope in the same slot order. */
        if (y->active && resolved->scope == y->active->scope)
            return y->current->bindings.data[resolved->slot_index];
        return resolved;
    }
    YBinding *b = y_find(y->current, n->name);
    if (!b)
        b = n->binding;
    return b;
}
static YValue read_cell(Y *y, YCell *c, YLoc loc) {
    if ((y->native_checks & Y_CHECK_LIFETIME) && !y_cell_alive(c)) y_fail(y, loc, "invalidated interior binding");
    if (c->alias) return read_cell(y, c->alias, loc);
    YValue value=y_cell_value(c);
    YAggregate *storage = value.aggregate;
    if ((y->native_checks & Y_CHECK_LIFETIME) && storage && !y_storage_alive(storage))
        y_fail(y,loc,"invalidated interior binding");
    return value;
}
bool y_readonly_location(YCell *cell) {
    for (; cell; cell = cell->alias)
        if (cell->readonly) return true;
    return false;
}
YCell *y_const_location(Y *y, YCell *cell, bool readonly, YLoc loc) {
    if (!readonly || y_readonly_location(cell)) return cell;
    YCell *view = y_cell(y, read_cell(y, cell, loc), true);
    view->alias = cell;
    return view;
}
YValue y_method_value(Y *y, YFunction *method, YCell *receiver, YLoc loc) {
    if (!receiver) y_fail(y, loc, "missing receiver");
    YValue object = read_cell(y, receiver, loc);
    if (!object.aggregate) y_fail(y, loc, "nil receiver");
    bool readonly = y_readonly_location(receiver);
    if (object.type->kind == Y_STRUCT && readonly)
        y_fail(y, loc, "structure method requires writable receiver");
    YValue result = {0};
    result.type = method->type;
    result.function = method;
    result.receiver = object.type->kind == Y_CLASS ? y_cell(y, object, readonly) : receiver;
    return result;
}
static bool truth(Y *y, YValue v, YLoc loc) {
    if (v.type->kind != Y_BOOL)
        y_fail(y, loc, "condition requires bool");
    return v.boolean;
}
static YValue boolean(Y *y, bool b) {
    YValue v = {0};
    v.type = y->boolean_type;
    v.boolean = b;
    return v;
}
static YValue integer(Y *y, YInt a, YType *t, YLoc loc) {
    if ((y->native_checks & Y_CHECK_OVERFLOW) && !y_int_fits(a, t->bits, t->sign))
        y_fail(y, loc, "integer overflow or conversion outside target range");
    YValue v = {0};
    v.type = t;
    v.integer = a;
    return v;
}
/* Narrow language integers fit in int64_t intermediates. Wider operands and
   operations needing the 512-bit representation keep the shared implementation. */
static bool narrow_pair(YValue *a, YValue *b) {
    return a->type->kind == Y_INT && b->type->kind == Y_INT &&
           a->type->bits <= 32 && b->type->bits <= 32;
}
static int64_t narrow_value(YValue *value) {
    int64_t magnitude = value->integer.words[0];
    return value->integer.negative ? -magnitude : magnitude;
}
static bool narrow_arithmetic(Y *, const char *, YValue *, YValue *, YType *, YLoc, YValue *);
static bool machine_arithmetic(Y *, const char *, YValue *, YValue *, YType *, YLoc, YValue *);
static YValue arithmetic(Y *y, const char *op, YValue a, YValue b, YType *t, YLoc loc) {
    if (!strcmp(op, "==") || !strcmp(op, "!=")) {
        bool equal = narrow_pair(&a, &b) ? narrow_value(&a) == narrow_value(&b) : y_equal(y, a, b);
        return boolean(y, equal == !strcmp(op, "=="));
    }
    if (!strcmp(op, "&&") || !strcmp(op, "||"))
        return boolean(y, !strcmp(op, "&&") ? (a.boolean && b.boolean) : (a.boolean || b.boolean));
    if (a.type->kind == Y_STR && b.type->kind == Y_STR && !strcmp(op, "+")) {
        char *out = y_alloc(y, a.text.size + b.text.size + 1);
        memcpy(out, a.text.data, a.text.size);
        memcpy(out + a.text.size, b.text.data, b.text.size);
        a.text = (YText){out, a.text.size + b.text.size};
        return a;
    }
    bool comparison =
        (!strcmp(op, "<") || !strcmp(op, ">") || !strcmp(op, "<=") || !strcmp(op, ">="));
    if (comparison) {
        int c = 0;
        if (narrow_pair(&a, &b)) {
            int64_t left = narrow_value(&a), right = narrow_value(&b);
            c = left < right ? -1 : left > right;
        } else if (a.type->kind == Y_INT && b.type->kind == Y_INT)
            c = y_int_compare(a.integer, b.integer);
        else if (a.type->kind == Y_STR && b.type->kind == Y_STR) {
            size_t n = a.text.size < b.text.size ? a.text.size : b.text.size;
            c = memcmp(a.text.data, b.text.data, n);
            if (!c)
                c = a.text.size < b.text.size ? -1 : a.text.size > b.text.size;
        } else if (a.type->kind == Y_CHAR)
            c = a.character == b.character  ? 0
                : a.character == 0x110000   ? -1
                : b.character == 0x110000   ? 1
                : a.character < b.character ? -1
                                            : 1;
        else {
            double x = a.type->kind == Y_INT ? y_int_real(a.integer) : a.real,
                   z = b.type->kind == Y_INT ? y_int_real(b.integer) : b.real;
            c = x < z ? -1 : x > z;
        }
        return boolean(y, !strcmp(op, "<")    ? c < 0
                          : !strcmp(op, ">")  ? c > 0
                          : !strcmp(op, "<=") ? c <= 0
                                              : c >= 0);
    }
    if (t->kind == Y_INT) {
        YValue narrow;
        if (machine_arithmetic(y, op, &a, &b, t, loc, &narrow)) return narrow;
        if (narrow_arithmetic(y, op, &a, &b, t, loc, &narrow)) return narrow;
        if ((y->native_checks & Y_CHECK_SHIFT) && (!strcmp(op, "<<") || !strcmp(op, ">>")) &&
            (b.integer.negative || !y_int_fits(b.integer, 32, true) ||
             b.integer.words[0] >= (uint32_t)t->bits))
            y_fail(y, loc, "invalid shift count");
        if ((y->native_checks & Y_CHECK_SHIFT) && !strcmp(op, "<<") && a.integer.negative)
            y_fail(y, loc, "left shift requires nonnegative value");
        return integer(y, y_int_op(y, op, a.integer, b.integer, loc), t, loc);
    }
    double x = a.type->kind == Y_INT ? y_int_real(a.integer) : a.real,
           z = b.type->kind == Y_INT ? y_int_real(b.integer) : b.real;
    if ((y->native_checks & Y_CHECK_DIVISION) && !strcmp(op, "/") && z == 0)
        y_fail(y, loc, "division by zero");
    double r = !strcmp(op, "+")   ? x + z
               : !strcmp(op, "-") ? x - z
               : !strcmp(op, "*") ? x * z
                                  : x / z;
    if (t->bits == 32)
        r = (double)(float)r;
    if ((y->native_checks & Y_CHECK_FINITE) && !isfinite(r))
        y_fail(y, loc, "non-finite arithmetic result");
    YValue v = {0};
    v.type = t;
    v.real = r == 0 ? 0 : r;
    return v;
}
#include "scalar.inc"
#include "scalar_ir.inc"
#include "numeric.inc"
#include "machine_integer.inc"

#ifndef Y1_AOT_ONLY
/* Numeric trees contain casts, checked arithmetic, typed math and numeric
   leaves. They cannot resize/rebind arrays or run collection. A prepared store
   can keep the checked array/index directly across its RHS evaluation. */
static void number_assign(Y *y,YNode *n) {
    YLoc loc=n->token.loc;
    YNode *target=n->left.data[0],*right=n->right.data[0];
    YAggregate *array=NULL;YCell *cell=NULL;size_t index=0;double old=0;
    if(target->kind==YN_INDEX) {
        array=scalar_array(y,target->a,loc);index=scalar_offset(y,target,array);
        if(n->fast_opcode)old=target->type->kind==Y_FLOAT?y_item_real(array,index):(double)y_item_integer(array,index);
    } else {
        cell=scalar_cell(y,binding(y,target)->cell,true,loc);
        if(n->fast_opcode)old=target->type->kind==Y_FLOAT?y_cell_real(cell):(double)y_cell_integer(cell);
    }
    double value=number_eval(y,right,NULL);YType *from=right->type;
    if(n->fast_opcode){from=n->syntax?n->syntax:target->type;value=number_op(y,n->fast_opcode,old,value,from,loc);}
    if(from!=target->type)value=number_convert(y,value,from,target->type,loc);
    value=value==0?0:value;
    if(array)y_item_number_set(array,index,value);else y_cell_number(cell,value);
}
static YFlow number_assignment(Y *y,YNode *n) {
    if(++y->steps>y->step_limit)y_fail(y,n->token.loc,"execution step limit exceeded");
    number_assign(y,n);return (YFlow){0};
}
static void number_initialize(Y *y,YNode *n) {
    double value=n->a?number_eval(y,n->a,NULL):0;
    if(n->a && n->a->type!=n->type)value=number_convert(y,value,n->a->type,n->type,n->token.loc);
    YBinding *b=scalar_binding(y,n);
    if(!b->cell || !b->cell->alive || b->cell->alias) {
        b->cell=y_local_cell(y,b,y_default(y,n->type),n->readonly);
        if(y->active)y_push(y,&y->current->owned,b->cell);
    }
    y_cell_number(b->cell,value);
}
#endif

static bool narrow_arithmetic(Y *y,const char *op,YValue *a,YValue *b,YType *type,YLoc loc,YValue *out) {
    if(type->bits>32 || !narrow_pair(a,b)) return false;
    unsigned char opcode=scalar_opcode(op);
    if(!opcode) return false;
    int64_t value=scalar_operation(y,opcode,narrow_value(a),narrow_value(b),type,loc);
    *out=(YValue){0};out->type=type;
    out->integer.words[0]=(uint32_t)(value<0?-value:value);out->integer.negative=value<0;
    return true;
}

static bool condition(Y *y,YNode *n) {
#ifndef Y1_AOT_ONLY
    if(n->fast_mode==2)return scalar_eval(y,n)!=0;
    if(n->numeric_mode==2)return number_eval(y,n,NULL)!=0;
#endif
    return truth(y,y_eval(y,n),n->token.loc);
}
#ifndef Y1_AOT_ONLY
/* A certified region has no calls into user code or aggregate declarations.
   Stay inside this executor across control flow, retaining the same observable
   statement/iteration budget and collection boundaries as ordinary execution. */
static int number_region_run(Y *y,YNode *n,bool track) {
    if(!n)return 0;
    if(track)scalar_tick(y,n);
    switch(n->kind) {
    case YN_EMPTY:return 0;
    case YN_BREAK:return 2;
    case YN_CONTINUE:return 3;
    case YN_VARIABLE:number_initialize(y,n);return 0;
    case YN_ASSIGN:number_assign(y,n);return 0;
    case YN_BLOCK:
        for(size_t i=0;i<n->body.size;++i) {
            int flow=number_region_run(y,n->body.data[i],track);if(flow)return flow;
        }
        return 0;
    case YN_IF:return number_region_run(y,condition(y,n->a)?n->first:n->second,track);
    case YN_FOR:case YN_WHILE:
        if(n->kind==YN_FOR)number_region_run(y,n->first,track);
        while(!n->a || condition(y,n->a)) {
            if(track && ++y->steps>y->step_limit)y_fail(y,n->token.loc,"execution step limit exceeded");
            int flow=number_region_run(y,n->kind==YN_FOR?n->second:n->first,track);
            if(flow==2)break;
            if(n->kind==YN_FOR)number_region_run(y,n->third,track);
        }
        return 0;
    default:y_fail(y,n->token.loc,"invalid numeric region");
    }
}
#endif
YCell *y_locate(Y *y, YNode *n) {
    if(n->native_place)return n->native_place(y,n);
#ifdef Y1_AOT_ONLY
    y_fail(y,n->token.loc,"missing compiled position");
#else
    YLoc loc = n->token.loc;
    if (n->kind == YN_INDEX && (scalar_tree(y,n) || n->numeric_mode==2)) return scalar_cell(y,scalar_element(y,n),false,loc);
    if (n->kind == YN_CALL && n->location) {
        YValue value = y_eval(y, n);
        if (n->function && n->function->returns_position) return y->returned_position;
        return y_cell(y, value, false);
    }
    if (n->kind == YN_NAME) {
        if (!strcmp(n->name, "this")) {
            if (!y->receiver)
                y_fail(y, loc, "missing receiver");
            return y->receiver;
        }
        if (y->receiver && y->active && y->active->owner && n->binding &&
            ((YBinding *)n->binding)->scope == y->active->owner->scope) {
            YType *owner = y->active->owner;
            for (size_t i = 0; i < owner->fields.size; ++i)
                if (!strcmp(((YParam *)owner->fields.data[i])->name, n->name)) {
                    YValue object = read_cell(y, y->receiver, loc);
                    if (!object.aggregate)
                        y_fail(y, loc, "nil receiver");
                    return y_const_location(y, object.aggregate->items[i],
                                            y_readonly_location(y->receiver), loc);
                }
        }
        YBinding *b = binding(y, n);
        if (!b || !b->cell)
            y_fail(y, loc, "variable not bound: %s", n->name);
        if ((y->native_checks & Y_CHECK_LIFETIME) && !b->cell->alive)
            y_fail(y, loc, "invalidated interior binding");
        return b->cell;
    }
    if (n->kind == YN_MEMBER) {
        if (n->binding && ((YBinding *)n->binding)->cell)
            return ((YBinding *)n->binding)->cell;
        YCell *base_slot = n->a->location ? y_locate(y, n->a) : NULL;
        YValue base = base_slot ? read_cell(y, base_slot, loc) : y_eval(y, n->a);
        if ((y->native_checks & Y_CHECK_NIL) && !base.aggregate)
            y_fail(y, loc, "nil receiver");
        if (n->field < 0 || (size_t)n->field >= base.aggregate->size)
            y_fail(y, loc, "member is not a location");
        YCell *c = base.aggregate->items[n->field];
        read_cell(y, c, loc);
        return y_const_location(y, c, y_readonly_location(base_slot), loc);
    }
    if (n->kind == YN_INDEX) {
        YCell *base_slot = n->a->location ? y_locate(y, n->a) : NULL;
        YValue base = base_slot ? read_cell(y, base_slot, loc) : y_eval(y, n->a);
        bool readonly = y_readonly_location(base_slot);
        YAggregate *a = base.aggregate;
        if ((y->native_checks & Y_CHECK_NIL) && !a)
            y_fail(y, loc, "missing array storage");
        size_t offset = 0, stride = a->size;
        for (size_t i = 0; i < n->body.size; ++i) {
            YValue idx = y_eval(y, n->body.data[i]);
            if ((y->native_checks & Y_CHECK_BOUNDS) && !y_int_fits(idx.integer, 32, true))
                y_fail(y, loc, "array index outside i32");
            int64_t index = (int64_t)idx.integer.words[0];
            if (idx.integer.negative)
                index = -index;
            int64_t length = a->shape[i];
            if (index < 0)
                index += length;
            if ((y->native_checks & Y_CHECK_BOUNDS) && (index < 0 || index >= length))
                y_fail(y, loc, "array index out of bounds");
            stride = a->rank==1 ? 1 : a->strides[i];
            offset += (size_t)index * stride;
        }
        if (n->body.size == a->rank) {
            YCell *c = y_position(y,n,a,offset);
            read_cell(y, c, loc);
            return y_const_location(y, c, readonly, loc);
        }
        YValue v = {0};
        v.type = n->type;
        YAggregate *region = y_array_view(y,a,offset,stride);
        v.aggregate=region;region->rank=a->rank-n->body.size;
        region->shape=y_alloc(y,region->rank*sizeof(*region->shape));
        memcpy(region->shape,a->shape+n->body.size,region->rank*sizeof(*region->shape));
        y_array_layout(y,region);
        return y_cell(y, v, readonly);
    }
    y_fail(y, loc, "expression has no location");
#endif
}
#ifndef Y1_AOT_ONLY
static YValue eval(Y *y, YNode *n) {
    YLoc loc = n->token.loc;
    YValue v = {0};
    v.type = n->type;
    switch (n->kind) {
    case YN_LITERAL:
        if(n->literal_value) return *n->literal_value;
        if (n->token.kind == YT_NUMBER) {
            /* The preferred literal type and rounded value are context independent. */
            if (!n->literal_value) {
                n->literal_value = y_alloc(y, sizeof(*n->literal_value));
                *n->literal_value = y_number(y, n->token);
            }
            return *n->literal_value;
        }
        if (n->token.kind == YT_STRING) {
            v.text = n->token.text;
            return v;
        }
        if (n->token.kind == YT_CHARACTER) {
            size_t at = 0;
            v.character = n->token.text.size ? y_decode(y, n->token.text, &at, loc) : 0x110000;
            return v;
        }
        if (v.type->kind == Y_BOOL)
            v.boolean = !strcmp(n->token.text.data, "true");
        return v;
    case YN_NAME:
        if (n->name[0] == '$') {
            if (!strcmp(n->name, "$#"))
                return integer(y, y_int(y->active?(int64_t)y->active->params.size:y->argc), n->type, loc);
            size_t index = (size_t)strtoul(n->name + 1, NULL, 10);
            if (y->active && index > 0) {
                return read_cell(y, y->current->params.data[index - 1], loc);
            }
            const char *text = index == 0                 ? (y->active?y->active->name:y->entry)
                               : index <= (size_t)y->argc ? y->argv[index - 1]
                                                          : "";
            v.text = (YText){(char *)text, strlen(text)};
            return v;
        }
        if (n->function) {
            if (n->function->owner)
                return y_method_value(y, n->function, y->receiver, loc);
            v.function = n->function;
            return v;
        }
        if (n->type->kind == Y_MODULE) {
            YBinding *b = binding(y, n);
            v.module = b->constant ? b->constant->module : NULL;
            return v;
        }
        v = read_cell(y, y_locate(y, n), loc);
        v.type = n->type;
        return v;
    case YN_ARRAY: {
        YType *t = n->type;
        YAggregate *a = y_alloc(y, sizeof(*a));
        v.aggregate = a;
        a->rank = t->rank;
        a->shape = y_alloc(y, a->rank * sizeof(int64_t));
        if (t->rank == 1) {
            a->shape[0] = 0;
            for (size_t i = 0; i < n->body.size; ++i)
                y_append(y, a, y_copy(y, y_eval(y, n->body.data[i])));
        } else {
            memcpy(a->shape, t->shape, t->rank * sizeof(int64_t));
            size_t count = 1;
            for (size_t i = 0; i < t->rank; ++i)
                count *= (size_t)t->shape[i];
            y_array_init(y,a,t->element,count);
            size_t z=0;
            for(size_t i=0;i<n->body.size;++i){
                YValue row=y_eval(y,n->body.data[i]);
                for(size_t j=0;j<row.aggregate->size;++j)y_item_set(y,a,z++,y_copy(y,y_item_value(row.aggregate,j)));
            }
        }
        return v;
    }
    case YN_NEW: {
        YType *t = n->type;
        size_t count = t->fields.size, roots = y->temporaries.size;
        YValue *initial = y_alloc(y, count * sizeof(*initial));
        for (size_t i = 0; i < n->labels.size; ++i) {
            for (size_t j = 0; j < count; ++j) {
                YParam *field = t->fields.data[j];
                if (strcmp(n->labels.data[i], field->name)) continue;
                initial[j] = y_copy(y, y_convert(y, y_eval(y, n->body.data[i]), field->type, loc));
                if (initial[j].aggregate || initial[j].receiver)
                    y_push(y, &y->temporaries, &initial[j]);
                break;
            }
        }
        YEnv *caller = y->current;
        YFunction *active = y->active;
        YCell *receiver = y->receiver;
        y->current = t->scope->parent;
        y->active = NULL;
        y->receiver = NULL;
        for (size_t i = 0; i < count; ++i) {
            if (initial[i].type) continue;
            YParam *field = t->fields.data[i];
            initial[i] = field->initial ?
                y_copy(y, y_convert(y, y_eval(y, field->initial), field->type, loc)) :
                y_default(y, field->type);
            if (initial[i].aggregate || initial[i].receiver)
                y_push(y, &y->temporaries, &initial[i]);
        }
        y->current = caller;
        y->active = active;
        y->receiver = receiver;
        v.aggregate = y_alloc(y, sizeof(*v.aggregate));
        v.aggregate->type = t;
        for (size_t i = 0; i < count; ++i)
            y_append(y, v.aggregate, initial[i]);
        y_push(y, &y->objects, v.aggregate);
        y->temporaries.size = roots;
        y1_free(y_runtime(y), initial);
        return v;
    }
    case YN_RECORD: {
        YType *t = n->type;
        v = y_default(y, t);
        for (size_t i = 0; i < n->labels.size; ++i)
            for (size_t j = 0; j < t->fields.size; ++j) {
                YParam *field = t->fields.data[j];
                if (!strcmp(n->labels.data[i], field->name))
                    y_cell_set(y,v.aggregate->items[j],
                        y_copy(y, y_convert(y, y_eval(y, n->body.data[i]), field->type, loc)));
            }
        return v;
    }
    case YN_MEMBER:
        if (!strcmp(n->name, "len")) {
            if (n->a->kind == YN_INDEX && n->a->op) {
                YValue base = y_eval(y, n->a->a);
                size_t dim = n->a->labels.size;
                if (dim >= base.aggregate->rank)
                    y_fail(y, loc, "invalid dimension");
                return integer(y, y_int(base.aggregate->shape[dim]), n->type, loc);
            }
            YValue base = y_eval(y, n->a);
            size_t length;
            if (base.type->kind == Y_STR) {
                size_t at = 0;
                length = 0;
                while (at < base.text.size) {
                    uint32_t c = y_decode(y, base.text, &at, loc);
                    length += c > 0xffff ? 2 : 1;
                }
            } else
                length = base.aggregate->size;
            return integer(y, y_int((int64_t)length), n->type, loc);
        }
        if (n->function) {
            v.function = n->function;
            if (n->function->owner) {
                YCell *receiver =
                    n->a->location ? y_locate(y, n->a) : y_cell(y, y_eval(y, n->a), false);
                receiver = y_const_location(y, receiver, n->a->readonly_path, loc);
                return y_method_value(y, n->function, receiver, loc);
            }
            return v;
        }
        return read_cell(y, y_locate(y, n), loc);
    case YN_INDEX:
        if (n->op) {
            YValue a = y_eval(y, n->a);
            if (n->labels.size >= a.aggregate->rank)
                y_fail(y, loc, "invalid dimension");
            return integer(y, y_int(a.aggregate->shape[n->labels.size]), n->type, loc);
        }
        {YCell saved;return read_cell(y,y_saved_location(y,n,&saved),loc);}
    case YN_UNARY:
        v = y_eval(y, n->a);
        if (!strcmp(n->op, "*"))
            return y_copy(y, v);
        if (!strcmp(n->op, "!")) {
            v.boolean = !v.boolean;
            return v;
        }
        if (!strcmp(n->op, "-")) {
            if (v.type->kind == Y_FLOAT)
                v.real = -v.real;
            else
                v = integer(y, y_int_op(y, "-", y_int(0), v.integer, loc), v.type, loc);
        } else if (!strcmp(n->op, "~")) {
            YInt minus = y_int_op(y, "-", y_int(0), v.integer, loc);
            minus = y_int_op(y, "-", minus, y_int(1), loc);
            if (!v.type->sign) {
                YInt all = y_int(0);
                for (int i = 0; i < v.type->bits; ++i)
                    all.words[i / 32] |= UINT32_C(1) << (i % 32);
                minus = y_int_op(y, "^", v.integer, all, loc);
            }
            v = integer(y, minus, v.type, loc);
        }
        return v;
    case YN_BINARY: {
        YValue a = y_eval(y, n->a);
        if (!strcmp(n->op, "&&") && !a.boolean)
            return a;
        if (!strcmp(n->op, "||") && a.boolean)
            return a;
        YValue b = y_eval(y, n->b);
        if (n->rhs_field) {
            if (!b.aggregate)
                y_fail(y, loc, "nil receiver in direct field match");
            b = read_cell(y, b.aggregate->items[n->rhs_field - 1], loc);
            b = y_convert(y, b, a.type, loc);
        }
        return arithmetic(y, n->op, a, b, n->type, loc);
    }
    case YN_CONDITIONAL:
        return y_convert(y, y_eval(y, truth(y, y_eval(y, n->a), loc) ? n->b : n->c), n->type, loc);
    case YN_SIZEOF: {
        size_t bytes, align;
        y_layout(y, n->syntax, &bytes, &align, loc);
        return integer(y, y_int((int64_t)bytes), n->type, loc);
    }
    case YN_CALL: {
        if (n->op && !strcmp(n->op, "resource")) {
            YValue raw = y_eval(y, n->body.data[0]);
            YValue release = y_eval(y, n->body.data[1]);
            if (raw.aggregate) {
                if (raw.aggregate->release)
                    y_fail(y, loc, "resource already has release action");
                raw.aggregate->release = release.function;
            }
            return raw;
        }
        if (n->op && !strcmp(n->op, "cstr")) {
            YValue text = y_eval(y, n->body.data[0]);
            if (memchr(text.text.data, 0, text.text.size))
                y_fail(y, loc, "C string contains NUL");
            v.type = n->type;
            v.aggregate = y_alloc(y, sizeof(*v.aggregate));
            v.aggregate->native = y_string(y, text.text.data, text.text.size);
            v.aggregate->native_kind = "cstr";
            v.aggregate->type = n->type;
            y_push(y, &y->objects, v.aggregate);
            return v;
        }
        if (n->op && !strcmp(n->op, "statement"))
            return y_eval(y, n->a);
        if (n->op && !strcmp(n->op, "cast"))
            return y_convert(y, y_eval(y, n->body.data[0]), n->type, loc);
        if (n->op && (!strcmp(n->op, "append") || !strcmp(n->op, "pop"))) {
            YNode *array = n->a->a;
            YCell *position = array->location ? y_locate(y, array) : NULL;
            if (y_readonly_location(position)) y_fail(y, loc, "write through const binding");
            YValue a = position ? read_cell(y, position, loc) : y_eval(y, array);
            if (!strcmp(n->op, "append")) {
                YValue value = y_convert(y, y_eval(y, n->body.data[0]), a.type->element, loc);
                y_append(y, a.aggregate, y_copy(y, value));
                return y_default(y, y_type(y, "void"));
            }
            if (!a.aggregate->size)
                y_fail(y, loc, "pop from empty array");
            v=y_array_pop(y,a.aggregate,loc);
            return v;
        }
        YFunction *f = n->function;
        YCell *receiver = NULL;
        size_t receiver_root = SIZE_MAX;
        if (!f) {
            YValue fn = y_eval(y, n->a);
            f = fn.function;
            receiver = fn.receiver;
        } else if (f->owner) {
            size_t first_root = y->temporaries.size;
            receiver = y_eval(y, n->a).receiver;
            if (f->returns_position && f->owner->kind == Y_CLASS &&
                n->a->kind == YN_MEMBER && n->a->a->kind == YN_NAME &&
                y->temporaries.size > first_root) {
                /* The call owns this snapshot. The returned position borrows the object. */
                receiver_root = y->temporaries.size - 1;
            }
        }
        if ((y->native_checks & Y_CHECK_NIL) && !f)
            y_fail(y, loc, "call of nil function");
        YCallArguments *arguments = y_arguments_begin(y, n->body.size);
        YVec args = arguments->arguments;
        for (size_t i = 0; i < n->body.size; ++i) {
            YNode *arg = n->body.data[i];
            YParam *p = f->params.data[i];
            YCell *at = arg->location ? y_locate(y, arg) : NULL;
            YValue value = at ? read_cell(y, at, loc) : y_eval(y, arg);
            value.type = arg->type;
            if (n->argument_fields && n->argument_fields[i]) {
                if (!value.aggregate)
                    y_fail(y, loc, "nil receiver in direct field match");
                at = y_const_location(y, value.aggregate->items[n->argument_fields[i] - 1],
                                      y_readonly_location(at), loc);
                value = read_cell(y, at, loc);
            }
            value = y_convert(y, value, p->type, loc);
            YCell *passed;
            if (at &&
                (p->type->kind == Y_STRUCT || p->type->kind == Y_ARRAY || p->type->kind == Y_STR)) {
                if (!p->readonly && y_readonly_location(at))
                    y_fail(y, loc, "writable argument required");
                passed = at;
            }
            else if (y_value_type(p->type)) {
                passed = &arguments->cells[i];
                *passed = (YCell){0};
                y_cell_set(y,passed, value); passed->alive = true;
            } else
                passed = y_cell(y, y_copy(y, value),
                                false); /* The call binds a cell separately from its view type. */
            if (!arg->location && (p->type->kind == Y_STRUCT || p->type->kind == Y_ARRAY || p->type->kind == Y_STR))
                passed->temporary_argument = true;
            YValue *boxed = &arguments->values[i];
            *boxed = value;
            y_hold_value(y, value);
            y_push(y, &args, boxed);
            y_push(y, &args, passed);
        }
        YValue result = y_call(y, f, args, receiver, loc);
        y_arguments_end(y);
        if (receiver_root != SIZE_MAX)
            *(YValue *)y->temporaries.data[receiver_root] = (YValue){0};
        return result;
    }
    default:
        y_fail(y, loc, "expression execution unavailable");
    }
}
#endif
YValue y_eval(Y *y, YNode *n) {
    YValue v;
    if(n->native_value)v=n->native_value(y,n);
#ifdef Y1_AOT_ONLY
    else y_fail(y,n->token.loc,"missing compiled expression");
#else
    else {
    if (n->fast_mode==2) {
        int64_t value=scalar_eval(y,n);YValue result={0};result.type=n->type;
        if(n->type->kind==Y_BOOL) result.boolean=value!=0;
        else {result.integer.words[0]=(uint32_t)(value<0?-value:value);result.integer.negative=value<0;}
        return result;
    }
    if (n->numeric_mode==2) return number_value(number_eval(y,n,NULL),n->type);
    v = eval(y, n);
    }
#endif
    y_hold_value(y,v);
    return v;
}

void y_hold_value(Y *y, YValue v) {
    if (v.aggregate || v.receiver) {
        /* A root's lifetime ends when its statement restores temporaries.size.
           Reuse only inactive slots; live nested calls keep distinct entries. */
        size_t index = y->temporaries.size;
        while (y->temporary_storage.size <= index)
            y_push(y, &y->temporary_storage, NULL);
        YValue *root = y->temporary_storage.data[index];
        if (!root) {
            root = y_alloc(y, sizeof(*root));
            y->temporary_storage.data[index] = root;
        }
        *root = v;
        y_push(y, &y->temporaries, root);
    }
}
/* Bindings and register workspaces do not escape a function. Location cells
   remain separate allocations so borrowed receivers and stale positions keep
   their original identity and invalidity after frame metadata is reclaimed. */
static void release_frame(Y *y, YEnv *frame) {
    for (size_t i = 0; i < frame->bindings.size; ++i)
        y1_free(y_runtime(y), frame->bindings.data[i]);
    void *storage[] = {frame->bindings.data, frame->params.data, frame->owned.data,
        frame->scalar_values, frame->scalar_cells, frame->scalar_locations,
        frame->scalar_bindings, frame->scalar_arrays, frame->scalar_dirty.data,
        frame->scalar_packed, frame->scalar_numbers, frame->scalar_dense,
        frame->scalar_dense_locations};
    for (size_t i = 0; i < sizeof(storage)/sizeof(*storage); ++i)
        if (storage[i]) y1_free(y_runtime(y), storage[i]);
    y1_free(y_runtime(y), frame);
}
static bool value_frame(YFunction *f) {
    if (f->value_frame) return f->value_frame == 2;
    f->value_frame = 1;
    if (f->returns_position) return false;
    for (size_t i = 0; i < f->params.size; ++i)
        if (!y_value_type(((YParam *)f->params.data[i])->type)) return false;
    for (size_t i = 0; i < f->results.size; ++i)
        if (!y_value_type(f->results.data[i])) return false;
    for (size_t i = 0; i < f->scope->bindings.size; ++i)
        if (!y_value_type(((YBinding *)f->scope->bindings.data[i])->type)) return false;
    f->value_frame = 2; return true;
}
YValue y_call(Y *y, YFunction *f, YVec given, YCell *receiver, YLoc loc) {
    y->returned_position = NULL;
    if (receiver && f->owner && f->owner->kind == Y_STRUCT && !y->collecting)
        y_collect(y, false);
    if (y->depth++ >= 256)
        y_fail(y, loc, "call stack exhausted");
    void *value_slots[8], *cell_slots[8];
    size_t count = f->params.size > 8 ? f->params.size : 8;
    YVec values = {count > 8 ? y_alloc(y, count * sizeof(void *)) : value_slots, 0, count};
    YVec cells = {count > 8 ? y_alloc(y, count * sizeof(void *)) : cell_slots, 0, count};
    for (size_t i = 0; i < given.size; i += 2) {
        y_push(y, &values, given.data[i]);
        y_push(y, &cells, given.data[i + 1]);
    }
    YEnv *caller = y->current;
    YFunction *active = y->active;
    YCell *saved_receiver = y->receiver;
    YValue default_values[8]; YCell default_cells[8];
    for (size_t i = values.size; i < f->params.size; ++i) {
        YParam *p = f->params.data[i];
        if (!p->initial)
            y_fail(y, loc, "missing argument");
        y->current = f->scope ? f->scope->parent : y->globals;
        y->active = NULL;
        y->receiver = NULL;
        bool inline_value = i < 8 && y_value_type(p->type);
        YValue *v = inline_value ? &default_values[i] : y_alloc(y, sizeof(*v));
        YCell*at=p->initial->location?y_locate(y,p->initial):NULL;
        *v=at?read_cell(y,at,loc):y_eval(y,p->initial);v->type=p->initial->type;
        if (p->argument_field) {
            if (!v->aggregate) y_fail(y,loc,"nil receiver in default direct field match");
            at = y_const_location(y, v->aggregate->items[p->argument_field - 1],
                                  y_readonly_location(at), loc);
            *v = read_cell(y,at,loc);
        }
        *v=y_convert(y,*v,p->type,loc);
        bool borrowed=p->type->kind==Y_STRUCT||p->type->kind==Y_ARRAY||p->type->kind==Y_STR;
        YCell *passed;
        if (at && borrowed) {
            if (!p->readonly && y_readonly_location(at))
                y_fail(y, loc, "writable argument required");
            passed = at;
        }
        else if (inline_value) { passed = &default_cells[i]; *passed = (YCell){0}; y_cell_set(y,passed,*v); passed->alive=true; }
        else passed = y_cell(y,y_copy(y,*v),false);
        if(borrowed&&!at)passed->temporary_argument=true;
        if(v->aggregate||v->receiver)y_push(y,&y->temporaries,v);
        y_push(y, &values, v);
        y_push(y, &cells, passed);
        y->current = caller;
        y->active = active;
        y->receiver = saved_receiver;
    }
    if (f->builtin) {
        YValue out = y_builtin_call(y, f, values, cells, loc);
        if (count > 8) { y1_free(y_runtime(y), values.data); y1_free(y_runtime(y), cells.data); }
        --y->depth;
        return out;
    }
    if (f->external) {
        YValue out = y_native_call(y, f, values, loc);
        if (count > 8) { y1_free(y_runtime(y), values.data); y1_free(y_runtime(y), cells.data); }
        --y->depth;
        return out;
    }
    bool reusable = value_frame(f);
    YEnv *frame = reusable ? f->available_frames : NULL;
    if (frame) f->available_frames = frame->available_next;
    else {
    frame = y_env(y, f->scope->parent, f->scope->file);
    frame->owner = f->owner;
    frame->bindings.capacity = f->scope->bindings.size;
    frame->bindings.data = y_alloc(y, frame->bindings.capacity * sizeof(void *));
    for (size_t i = 0; i < f->scope->bindings.size; ++i) {
        YBinding *old = f->scope->bindings.data[i];
        YBinding *b = y_alloc(y, sizeof(*b));
        *b = *old;
        b->cell = NULL;
        frame->bindings.data[frame->bindings.size++] = b;
    }
    if (reusable) {
        size_t size = f->scope->bindings.size + f->params.size;
        frame->value_cells = y_alloc(y, (size ? size : 1) * sizeof(*frame->value_cells));
        frame->return_values = y_alloc(y, f->results.size * sizeof(*frame->return_values));
        frame->return_slots = y_alloc(y, f->results.size * sizeof(*frame->return_slots));
    }
    }
    frame->params.size = frame->owned.size = 0;
    for (size_t i = 0; i < frame->bindings.size; ++i)
        ((YBinding *)frame->bindings.data[i])->cell = NULL;
    for (size_t i = 0; i < f->params.size; ++i) {
        YParam *p = f->params.data[i];
        bool borrowed = p->type->kind == Y_STRUCT || p->type->kind == Y_ARRAY || p->type->kind == Y_STR;
        YCell *parameter = cells.data[i];
        if (reusable) {
            parameter = &frame->value_cells[f->scope->bindings.size + i];
            *parameter = (YCell){0}; y_cell_set(y,parameter, *(YValue *)values.data[i]); parameter->alive = true;
        }
        y_push(y, &frame->params, parameter);
        bool owns_temporary = parameter->temporary_argument;
        if (!borrowed || owns_temporary) y_push(y, &frame->owned, parameter);
        parameter->temporary_argument = false;
        if (!strcmp(p->name, "_"))
            continue;
        YBinding *b = y_find(frame, p->name);
        b->cell = parameter;
        b->type = p->type;
        b->borrowed = borrowed && !owns_temporary;
    }
    y_push(y, &y->frames, frame);
    y->current = frame;
    y->active = f;
    y->receiver = receiver;
    if (receiver)
        read_cell(y, receiver, loc);
    YFlow flow = y_exec(y, f->body);
    /* A normal return already snapshots values as it evaluates each operand. */
    YVec out = flow.values;
    for (size_t i = 0; i < out.size; ++i) {
        YValue *v = out.data[i];
        *v = y_convert(y, *v, f->results.data[i], loc);
    }
    for (size_t i = 0; i < frame->owned.size; ++i) {
        YCell *cell = frame->owned.data[i];
        cell->alive = false;
        y_invalidate(y,y_cell_value(cell));
    }
    if (y->frames.size)
        --y->frames.size;
    y->current = caller;
    y->active = active;
    y->receiver = saved_receiver;
    --y->depth;
    if (reusable) { frame->available_next = f->available_frames; f->available_frames = frame; }
    else release_frame(y, frame);
    if (count > 8) { y1_free(y_runtime(y), values.data); y1_free(y_runtime(y), cells.data); }
    y->results = out;
    y->returned_position = NULL;
    if (f->returns_position) {
        if (!flow.position) y_fail(y, loc, "position-returning function fell through");
        if (!y->collecting) y_collect(y, false);
        read_cell(y, flow.position, loc);
        YCell *result = flow.position;
        if (f->result_readonly) {
            YCell *view = y_cell(y, read_cell(y, result, loc), true);
            view->alias = result;
            result = view;
        }
        y->returned_position = result;
        return y_convert(y, read_cell(y, result, loc), f->results.data[0], loc);
    }
    if (f->results.size && !flow.flow)
        y_fail(y, loc, "value-returning function fell through");
    return out.size == 1 ? *(YValue *)out.data[0] : y_default(y, y_type(y, "void"));
}
static bool same_location(YCell *left, YCell *right) {
    while(left->alias)left=left->alias;
    while(right->alias)right=right->alias;
    if (left == right) return true;
    if(left->storage && right->storage && left->type==right->type &&
       y_array_data(left->storage)+left->index*left->storage->element_size==
       y_array_data(right->storage)+right->index*right->storage->element_size)return true;
    if (y_cell_value(left).type->kind != Y_ARRAY || y_cell_value(right).type->kind != Y_ARRAY) return false;
    YAggregate *a = y_cell_value(left).aggregate, *b = y_cell_value(right).aggregate;
    if (a == b) return true;
    if (!a->size || a->size != b->size || a->rank != b->rank ||
        memcmp(a->shape, b->shape, a->rank * sizeof(int64_t))) return false;
    if(a->element && b->element)return y_array_data(a)==y_array_data(b);
    return !memcmp(a->items,b->items,a->size*sizeof(YCell *));
}
static YCell *each_cell(Y *y, YNode *decl) {
    if (decl->kind == YN_VARIABLE) {
        y_exec(y, decl);
        return y_find(y->current, decl->name)->cell;
    }
    if (decl->a->kind == YN_NAME && !strcmp(decl->a->name, "_")) return NULL;
    return y_locate(y, decl->a);
}
void y_check_traversal_edit(Y *y, YAggregate *array, YLoc loc) {
    for (YEachFrame *loop = y->each; loop; loop = loop->parent)
        for (YAggregate *source = loop->array; source; source = source->borrow_source)
            if (source == array) y_fail(y, loc, "structure change during array traversal");
}

YFlow y_each(Y *y, YNode *n) {
    YLoc loc = n->token.loc;
    YCell *source_cell = n->a->location ? y_locate(y, n->a) : NULL;
    YValue source = source_cell ? read_cell(y, source_cell, loc) : y_eval(y, n->a);
    bool array = source.type->kind == Y_ARRAY;
    if (n->ref_each && !source_cell)
        y_fail(y, loc, "ref foreach requires an array position");
    bool readonly = y_readonly_location(source_cell);
    size_t roots = y->temporaries.size;
    y_push(y, &y->temporaries, &source);
    YCell *target = n->ref_each ? NULL : each_cell(y, n->first);
    YEachFrame loop = {.parent=y->each, .array=array ? source.aggregate : NULL,
                        .ref_key=n->ref_each ? n->first->binding : NULL,
                        .view_key=n->b ? n->b->binding : NULL};
    if (n->b) {
        YValue view = source;
        view.type = n->b->type;
        loop.view.cell = y_cell(y, view, readonly);
    }
    y->each = &loop;
    YFlow result = {0};
    size_t at = 0;
    size_t count = array ? (size_t)source.aggregate->shape[0] : 0;
    for (size_t index = 0; array ? index < count : at < source.text.size; ++index) {
        YCell position;
        YCell *retained_position = NULL;
        YValue item = {0};
        if (!array) {
            item.type = y_type(y, "char");
            item.character = y_decode(y, source.text, &at, loc);
        } else if (source.aggregate->rank == 1) {
            if (n->ref_each) {
                if (n->first->type->kind == Y_STRUCT && source.aggregate->element)
                    retained_position = y_alloc(y, sizeof(*retained_position));
                loop.ref.cell = y_array_borrow(source.aggregate, index,
                                                retained_position ? retained_position : &position);
                if (source.aggregate->element) loop.ref.cell->readonly = readonly;
                else loop.ref.cell = y_const_location(y, loop.ref.cell, readonly, loc);
            }
            else item = y_item_value(source.aggregate, index);
        } else {
            YAggregate *storage = source.aggregate;
            size_t width = storage->strides[0];
            item.type = n->ref_each ? n->first->type :
                y_array_type(y, source.type->element, storage->shape + 1, storage->rank - 1);
            YAggregate *region = y_array_view(y, storage, index * width, width);
            region->rank = storage->rank - 1;
            region->shape = storage->shape + 1;
            y_array_layout(y, region);
            item.aggregate = region;
            if (n->ref_each) loop.ref.cell = retained_position = y_cell(y, item, readonly);
        }
        if (target) y_write(y, target, y_convert(y, item, y_cell_value(target).type, loc), loc);
        result = y_exec(y, n->second);
        if (retained_position) retained_position->alive = false;
        loop.ref.cell = NULL;
        if (result.flow == 1 || result.flow == 2) break;
    }
    y->each = loop.parent;
    y->temporaries.size = roots;
    return result.flow == 1 ? result : (YFlow){0};
}
#ifndef Y1_AOT_ONLY
static YFlow execute(Y *y, YNode *n) {
    YFlow next = {0};
    if (!n)
        return next;
    YLoc loc = n->token.loc;
    if (++y->steps > y->step_limit)
        y_fail(y, loc, "execution step limit exceeded");
    switch (n->kind) {
    case YN_BLOCK:
        for (size_t i = 0; i < n->body.size; ++i) {
            YFlow f = y_exec(y, n->body.data[i]);
            if (f.flow)
                return f;
        }
        break;
    case YN_VARIABLE: {
        /* Typed initialization never boxes a numeric initializer on a reused
           local slot. Initializations may write a const declaration's slot. */
        /* VM_ONLY_BEGIN */
        if(number_type(n->type) && (!n->a || n->a->numeric_mode==2)) {
            number_initialize(y,n);break;
        }
        /* VM_ONLY_END */
        YValue v;
        if (n->a) {
            YValue source = y_eval(y, n->a);
            v = y_convert(y, source, n->type, loc);
            if (v.aggregate == source.aggregate)
                v = y_copy(y, v);
        } else v = y_default(y, n->type);
        YBinding *b = binding(y, n);
        /* Scalar slots cannot be captured by method values or stored as references.
           Reinitializing a loop declaration can therefore reuse its live slot. */
        bool scalar = n->type->kind == Y_INT || n->type->kind == Y_FLOAT ||
                      n->type->kind == Y_BOOL || n->type->kind == Y_CHAR;
        if (scalar && b->cell && b->cell->alive && !b->cell->alias)
            y_cell_set(y,b->cell,v);
        else {
            b->cell = y_local_cell(y, b, v, n->readonly);
            if (y->active) y_push(y, &y->current->owned, b->cell);
        }
        break;
    }
    case YN_ASSIGN: {
        if (strcmp(n->op, "=")) {
            YNode *target = n->left.data[0];
            YCell saved;YCell *at = y_saved_location(y, target,&saved);
            if(scalar_type(target->type) && scalar_tree(y,n->right.data[0])) {
                int64_t old_scalar=scalar_read(y,at,loc);
                if(!n->fast_opcode) {
                    size_t length=strlen(n->op);char operation[4]={0};memcpy(operation,n->op,length-1);
                    n->fast_opcode=scalar_opcode(operation);
                }
                int64_t rhs_scalar=scalar_eval(y,n->right.data[0]);
                scalar_store(y,at,scalar_operation(y,n->fast_opcode,old_scalar,rhs_scalar,target->type,loc),loc);
                break;
            }
            /* VM_ONLY_BEGIN */
            if (number_type(target->type) && ((YNode *)n->right.data[0])->numeric_mode == 2) {
                double old_number = number_get(y, at, loc);
                if (!n->fast_opcode) {
                    char operation[4] = {0}; memcpy(operation, n->op, strlen(n->op) - 1);
                    n->fast_opcode = scalar_opcode(operation);
                }
                YNode *right = n->right.data[0];
                double rhs_number = number_eval(y, right, NULL);
                YType *operation_type = n->syntax ? n->syntax : target->type;
                double value = number_op(y, n->fast_opcode, old_number, rhs_number, operation_type, loc);
                value = number_convert(y, value, operation_type, target->type, loc);
                number_store(y, at, value, target->type, loc);
                break;
            }
            /* VM_ONLY_END */
            YValue old = y_copy(y, read_cell(y, at, loc));
            YValue rhs = y_eval(y, n->right.data[0]);
            size_t len = strlen(n->op);
            char op[4] = {0};
            memcpy(op, n->op, len - 1);
            YValue value = arithmetic(y, op, old, rhs, n->syntax?n->syntax:old.type, loc);
            y_write(y, at, y_convert(y, value, target->type, loc), loc);
            break;
        }
        if (n->left.size == 1 && n->right.size == 1) {
            YNode *target = n->left.data[0];
            bool discard = target->kind == YN_NAME && !strcmp(target->name, "_");
            YCell saved;YCell *at = discard ? NULL : y_saved_location(y, target,&saved);
            if(!discard && scalar_type(target->type) && scalar_tree(y,n->right.data[0])) {
                scalar_store(y,at,scalar_eval(y,n->right.data[0]),loc);break;
            }
            /* VM_ONLY_BEGIN */
            if (!discard && number_type(target->type) && ((YNode *)n->right.data[0])->numeric_mode == 2) {
                YNode *right=n->right.data[0];double value=number_eval(y,right,NULL);
                if(right->type!=target->type)value=number_convert(y,value,right->type,target->type,loc);
                number_store(y,at,value,target->type,loc);break;
            }
            /* VM_ONLY_END */
            YValue value = y_copy(y, y_eval(y, n->right.data[0]));
            if (at) {
                read_cell(y, at, loc);
                y_write(y, at, y_convert(y, value, target->type, loc), loc);
            }
            break;
        }
        void *target_slots[8], *value_slots[8]; YValue assigned_values[8];
        bool small_assignment = n->left.size <= 8;
        YCell saved_slots[8];YCell *saved=small_assignment?saved_slots:y_alloc(y,n->left.size*sizeof(*saved));
        YVec targets = {small_assignment ? target_slots : NULL, 0, small_assignment ? 8 : 0};
        for (size_t i = 0; i < n->left.size; ++i) {
            YNode *left = n->left.data[i];
            if (left->kind == YN_NAME && !strcmp(left->name, "_")) {
                y_push(y, &targets, NULL);
                continue;
            }
            YCell *at = y_saved_location(y, left,&saved[i]);
            while (at->alias) at = at->alias;
            for (size_t j = 0; j < targets.size; ++j)
                if ((y->native_checks & Y_CHECK_DUPLICATE) && targets.data[j] && same_location(targets.data[j], at))
                    y_fail(y, loc, "duplicate assignment target");
            y_push(y, &targets, at);
        }
        YVec values = {small_assignment ? value_slots : NULL, 0, small_assignment ? 8 : 0};
        if (n->right.size == 1) {
            YValue v = y_eval(y, n->right.data[0]);
            if (n->left.size > 1) {
                for (size_t i = 0; i < y->results.size; ++i) {
                    YValue *item = small_assignment ? &assigned_values[values.size] : y_alloc(y, sizeof(*item));
                    *item = y_copy(y, *(YValue *)y->results.data[i]);
                    if (item->aggregate || item->receiver) y_push(y, &y->temporaries, item);
                    y_push(y, &values, item);
                }
            } else {
                YValue *item = small_assignment ? &assigned_values[values.size] : y_alloc(y, sizeof(*item));
                *item = y_copy(y, v);
                if (item->aggregate || item->receiver) y_push(y, &y->temporaries, item);
                y_push(y, &values, item);
            }
        } else
            for (size_t i = 0; i < n->right.size; ++i) {
                YValue *item = small_assignment ? &assigned_values[values.size] : y_alloc(y, sizeof(*item));
                *item = y_copy(y, y_eval(y, n->right.data[i]));
                if (item->aggregate || item->receiver) y_push(y, &y->temporaries, item);
                y_push(y, &values, item);
            }
        if (values.size != n->left.size)
            y_fail(y, loc, "assignment arity mismatch");
        for (size_t i = 0; i < targets.size; ++i) {
            YCell *cell = targets.data[i];
            if (cell) {
                read_cell(y, cell, loc);
                YNode *left = n->left.data[i];
                *(YValue *)values.data[i] = y_convert(y, *(YValue *)values.data[i], left->type, loc);
            }
        }
        for (size_t i = 0; i < targets.size; ++i)
            if (targets.data[i])
                y_write(y, targets.data[i], *(YValue *)values.data[i], loc);
        break;
    }
    case YN_IF:
        return y_exec(y, condition(y,n->a) ? n->first : n->second);
    case YN_WHILE:
    case YN_FOR:
        if (n->kind == YN_FOR)
            y_exec(y, n->first);
        while (!n->a || condition(y,n->a)) {
            if (++y->steps > y->step_limit)
                y_fail(y, loc, "execution step limit exceeded");
            YFlow f = y_exec(y, n->kind == YN_WHILE ? n->first : n->second);
            if (f.flow == 1)
                return f;
            if (f.flow == 2)
                break;
            if (n->kind == YN_FOR)
                y_exec(y, n->third);
        }
        break;
    case YN_EACH: return y_each(y, n);
    case YN_SWITCH: {
        YValue value = y_eval(y, n->a);
        YNode *selected = NULL, *fallback = NULL;
        for (size_t i = 0; i < n->arms.size; ++i) {
            YNode *arm = n->arms.data[i];
            if (arm->fallback)
                fallback = arm;
            for (size_t j = 0; j < arm->labels.size; ++j)
                if (y_equal(y, value,
                            y_convert(y, y_eval(y, arm->labels.data[j]), value.type, loc)))
                    selected = arm;
        }
        return y_exec(y, selected ? selected : fallback);
    }
    case YN_RETURN:
        next.flow = 1;
        if (y->active->returns_position) {
            next.position = y_locate(y, n->right.data[0]);
            return next;
        }
        for (size_t i = 0; i < n->right.size; ++i) {
            y_flow_append(y, &next, y_copy(y, y_eval(y, n->right.data[i])));
        }
        return next;
    case YN_BREAK:
        next.flow = 2;
        return next;
    case YN_CONTINUE:
        next.flow = 3;
        return next;
    case YN_IMPORT:
        for (size_t i = 0; i < y->modules.size; ++i) {
            YModule *m = y->modules.data[i];
            if (m->scope == n->module && !m->executed) {
                m->executed = true;
                YEnv *saved = y->current;
                y->current = m->scope;
                y_exec(y, m->tree);
                y->current = saved;
            }
        }
        break;
    case YN_FUNCTION:
    case YN_TYPE:
    case YN_ALIAS:
    case YN_EMPTY:
        break;
    default:
        y_eval(y, n);
        break;
    }
    return next;
}

#endif
#include "numeric_ir.inc"
#ifndef Y1_AOT_ONLY
void y_prepare(Y *y,YNode *node) {
    if(!node || node->prepared) return;
    node->prepared=true;
    y_prepare(y,node->a);y_prepare(y,node->b);y_prepare(y,node->c);
    y_prepare(y,node->first);y_prepare(y,node->second);y_prepare(y,node->third);
    YVec vectors[]={node->body,node->left,node->right,node->arms};
    for(size_t v=0;v<sizeof(vectors)/sizeof(*vectors);++v)
        for(size_t i=0;i<vectors[v].size;++i) y_prepare(y,vectors[v].data[i]);
    if(node->kind==YN_FUNCTION && node->function) {
        y_prepare(y,node->function->body);
        for(size_t i=0;i<node->function->params.size;++i) y_prepare(y,((YParam *)node->function->params.data[i])->initial);
    }
    scalar_tree(y,node);scalar_statements(y,node);scalar_compile(y,node);
    number_tree(y,node);
    if(node->kind==YN_ASSIGN && node->left.size==1 && node->right.size==1) {
        YNode *target=node->left.data[0],*right=node->right.data[0];
        if(number_type(target->type) && right->numeric_mode==2 &&
           ((target->kind==YN_INDEX && target->numeric_mode==2) || scalar_name(target))) {
            if(strcmp(node->op,"=")){
                char op[4]={0};size_t size=strlen(node->op);memcpy(op,node->op,size-1);
                node->fast_opcode=scalar_opcode(op);
            }
            if(!strcmp(node->op,"=") || node->fast_opcode)node->native_statement=number_assignment;
        }
    }
    if(node->kind==YN_SWITCH)for(size_t arm=0;arm<node->arms.size;++arm){
        YNode *branch=node->arms.data[arm];for(size_t label=0;label<branch->labels.size;++label)y_prepare(y,branch->labels.data[label]);
    }
    node->numeric_region=number_region_statement(node);
    numeric_region_compile(y,node);
}
#else
void y_prepare(Y*y,YNode*node){y_fail(y,node?node->token.loc:(YLoc){0},"AST preparation is unavailable in compiled programs");}
#endif
YFlow y_exec(Y *y, YNode *n) {
    size_t roots = y->temporaries.size;
    if (!y->collecting && y->objects.size && y->steps >= y->next_collection)
        y_collect_step(y);
    YFlow out = {0};
    bool running=y->scalar_running;
#ifndef Y1_AOT_ONLY
    if(n && n->numeric_region && !running){y->scalar_running=true;++y->scalar_epoch;}
#endif
    if(n && n->native_statement){
        if(!n->numeric_region)y->scalar_running=false;
        out=n->native_statement(y,n);
    }
#ifdef Y1_AOT_ONLY
    else if(n)y_fail(y,n->token.loc,"missing compiled statement");
#else
    else if(n && n->numeric_region && n->fast_statement!=2) {
        if(!n->region_plan || y->objects.size || y->step_limit!=UINT64_MAX ||
           !numeric_region_execute(y,n->region_plan))
            out.flow=number_region_run(y,n,y->objects.size!=0 || y->step_limit!=UINT64_MAX);
    }
    else if(n && (!y->active || !y->active->returns_position) && n->fast_statement==2) {
        if(!y->scalar_running)++y->scalar_epoch;
        y->scalar_running=true;
        /* Pure scalar blocks cannot create classes or call user code. With no
           heap objects or finite execution budget, per-statement ticks are unobservable. */
        if(n->scalar_plan && !y->objects.size && y->step_limit==UINT64_MAX)scalar_run_plan(y,n->scalar_plan,&out);
        else out.flow=scalar_execute(y,n,&out,y->objects.size!=0 || y->step_limit!=UINT64_MAX);
    } else {if(!n || !n->numeric_region)y->scalar_running=false;out=execute(y,n);}
#endif
    y->scalar_running=running;
    y->temporaries.size = roots;
    return out;
}
bool y_c_condition(Y*y,YNode*n){return condition(y,n);}
YBinding *y_c_binding(Y*y,YNode*n){return binding(y,n);}
YValue y_c_read(Y*y,YCell*c,YLoc l){return read_cell(y,c,l);}
bool y_c_truth(Y*y,YValue v,YLoc l){return truth(y,v,l);}
YValue y_c_boolean(Y*y,bool b){return boolean(y,b);}
YValue y_c_integer(Y*y,YInt v,YType*t,YLoc l){return integer(y,v,t,l);}
YValue y_c_arithmetic(Y*y,const char*o,YValue a,YValue b,YType*t,YLoc l){return arithmetic(y,o,a,b,t,l);}
bool y_c_same_location(YCell*a,YCell*b){return same_location(a,b);}
YCell *y_c_each_cell(Y*y,YNode*n){return each_cell(y,n);}
void y_c_scalar_begin(Y*y,YScalarPlan*p,YCScalar*c){ir_begin(y,p,c);}
void y_c_scalar_finish(YCScalar*c){ir_flush(c);c->y->scalar_context=c->parent;}
void y_c_scalar_check(YCScalar*c,size_t reg,bool write,YLoc l){scalar_cell(c->y,c->cells[reg],write,l);}
void y_c_scalar_write(YCScalar*c,YCell*cell,int64_t v,YLoc l){ir_write(c,cell,v,l,false);}
void y_c_scalar_init(YCScalar*c,YNode*site,uint16_t symbol,int64_t value,bool array){
    c->values[symbol]=value;YScalarInstruction op={0};op.op=array?IR_INIT_ARRAY:IR_INIT;op.site=site;op.out=symbol;op.a=symbol;ir_initialize(c,&op);
}
YAggregate *y_c_scalar_array(YCScalar*c,uint16_t symbol,YNode*site){return ir_storage(c,symbol,site);}
int64_t y_c_scalar_read(YCScalar*c,YCell*cell,YLoc l){return scalar_read(c->y,cell,l);}
void y_c_scalar_pack_flush(YCPacked*p){ir_pack_flush(p);}
void y_c_scalar_pack_load(YCScalar*c,YCPacked*p,uint16_t symbol,YNode*site,size_t count){
    YAggregate*array=ir_storage(c,symbol,site);
    if(array->size!=count)y_fail(c->y,site->token.loc,"array shape mismatch");
    for(size_t i=0;i<count;++i)p->values[i]=y_item_integer(array,i);
    p->size=count;p->storage=array;
}
