/* Whole-module C11 emission using typed storage and callable signatures. */
typedef struct DirectTraversal {
    struct DirectTraversal *parent;
    YBinding *binding, *view;
    size_t index, array;
} DirectTraversal;

typedef struct {
    Graph *graph;
    YFunction *function;
    size_t serial;
    DirectTraversal *traversal;
} DirectC;

static bool direct_class(YType *type) {
    if (!type || type->kind != Y_CLASS || type->destructor) return false;
    for (size_t i = 0; i < type->fields.size; ++i) {
        YType *member = ((YParam *)type->fields.data[i])->type;
        if (member->kind != Y_BOOL && member->kind != Y_STR &&
            !(member->kind == Y_INT && member->sign && member->bits == 32))
            return false;
    }
    return true;
}

static bool direct_owns(YType *type) {
    return type->kind == Y_CLASS || type->kind == Y_FUNCTION;
}

static bool direct_scalar(YType *type) {
    return type->kind == Y_BOOL || type->kind == Y_CHAR || type->kind == Y_STR ||
           (type->kind == Y_INT && type->bits <= 64) ||
           (type->kind == Y_FLOAT && (type->bits == 32 || type->bits == 64));
}

static bool direct_struct(YType *type) {
    if (!type || type->kind != Y_STRUCT || !type->fields.size || type->methods.size) return false;
    for (size_t i = 0; i < type->fields.size; ++i) {
        YParam *field = type->fields.data[i];
        if (field->initial || (!direct_scalar(field->type) && !direct_struct(field->type))) return false;
    }
    return true;
}

static bool direct_i32(YType *type) {
    return type->kind == Y_INT && type->sign && type->bits == 32;
}

static bool direct_length(YNode *n) {
    return n->kind == YN_MEMBER && !n->binding && n->a->type && !strcmp(n->name, "len") &&
           (n->a->type->kind == Y_ARRAY || n->a->type->kind == Y_STR);
}

static bool direct_array(YType *type) {
    return type && type->kind == Y_ARRAY && type->rank == 1 &&
           (direct_scalar(type->element) || direct_struct(type->element) || direct_class(type->element)) &&
           type->shape[0] <= INT32_MAX;
}

static bool direct_type(YType *type) {
    if (!type) return false;
    if (direct_scalar(type)) return true;
    switch (type->kind) {
    case Y_VOID: case Y_NIL: return true;
    case Y_CLASS: return direct_class(type);
    case Y_STRUCT: return direct_struct(type);
    case Y_ARRAY: return direct_array(type);
    case Y_FUNCTION:
        if (type->results.size > 1) return false;
        for (size_t i = 0; i < type->params.size; ++i)
            if (!direct_type(type->params.data[i]) || ((YType *)type->params.data[i])->kind == Y_STR ||
                ((YType *)type->params.data[i])->kind == Y_VOID || ((YType *)type->params.data[i])->kind == Y_NIL ||
                ((YType *)type->params.data[i])->kind == Y_STRUCT)
                return false;
        return !type->results.size || (((YType *)type->results.data[0])->kind != Y_ARRAY &&
                                      direct_type(type->results.data[0]));
    default: return false;
    }
}

static bool direct_expression(YNode *);
static bool direct_statements(YNode *);
static bool direct_stable_rhs(YNode *);

static bool direct_position_type(YFunction *function) {
    if (!function || !function->returns_position || function->results.size != 1) return false;
    for (size_t i = 0; i < function->params.size; ++i)
        if (direct_owns(((YParam *)function->params.data[i])->type)) return false;
    YType *type = function->results.data[0];
    return !direct_owns(type) && direct_type(type) && type->kind != Y_VOID &&
           type->kind != Y_NIL && type->kind != Y_ARRAY;
}

static bool direct_arguments(YVec nodes) {
    for (size_t i = 0; i < nodes.size; ++i)
        if (!direct_expression(nodes.data[i])) return false;
    return true;
}

static bool direct_function(YFunction *function) {
    return function && !function->builtin && !function->external &&
        (!function->owner || direct_class(function->owner)) &&
        (!function->returns_position || direct_position_type(function)) && direct_type(function->type);
}

static bool direct_position_body(YFunction *function, YNode *n) {
    if (!n) return true;
    if (n->kind == YN_RETURN) {
        if (n->right.size != 1) return false;
        YNode *value = n->right.data[0];
        if (value->kind == YN_CALL) return direct_position_type(value->function);
        if (value->kind == YN_MEMBER) return !value->binding && value->a->kind == YN_NAME;
        return value->kind == YN_NAME && value->binding &&
            ((YBinding *)value->binding)->scope != function->scope;
    }
    if (n->kind == YN_BLOCK)
        for (size_t i = 0; i < n->body.size; ++i)
            if (!direct_position_body(function, n->body.data[i])) return false;
    return direct_position_body(function, n->first) && direct_position_body(function, n->second);
}

static bool direct_builtin(YFunction *function) {
    if (!function || !function->builtin) return false;
    const char *id = function->builtin->id;
    return !strcmp(id, "global_out_str") || !strcmp(id, "global_out_i32") ||
        !strcmp(id, "global_assert_bool") || !strcmp(id, "global_assert_bool_str");
}

static bool direct_expression(YNode *n) {
    if (!n) return true;
    if (!direct_type(n->type) || n->rhs_field) return false;
    if (n->type->kind == Y_VOID && n->kind != YN_CALL) return false;
    switch (n->kind) {
    case YN_ARRAY: return direct_array(n->type) && direct_arguments(n->body);
    case YN_INDEX:
        return !n->op && n->body.size == 1 && direct_array(n->a->type) &&
               direct_expression(n->a) && direct_arguments(n->body);
    case YN_LITERAL: return n->literal_value != NULL;
    case YN_NAME:
        return n->name[0] == '$' || !strcmp(n->name, "this") ||
            (n->function ? direct_function(n->function) && !n->function->returns_position : n->binding != NULL);
    case YN_MEMBER:
        if (n->binding) return n->function ? direct_function(n->function) && !n->function->returns_position : true;
        if (direct_length(n)) return direct_expression(n->a);
        if (direct_struct(n->a->type)) return direct_expression(n->a);
        return direct_class(n->a->type) && direct_expression(n->a) &&
            (n->function ? direct_function(n->function) && !n->function->returns_position : n->type->kind != Y_FUNCTION);
    case YN_NEW:
        return direct_class(n->type) && direct_arguments(n->body);
    case YN_RECORD:
        return direct_struct(n->type) && direct_arguments(n->body);
    case YN_UNARY:
        return (!strcmp(n->op, "!") || direct_i32(n->type) ||
                (!strcmp(n->op, "-") && n->type->kind == Y_INT && n->type->sign)) &&
               direct_expression(n->a);
    case YN_BINARY:
        if (direct_array(n->a->type))
            return (!strcmp(n->op, "==") || !strcmp(n->op, "!=")) && direct_array(n->b->type) &&
                   n->a->type->element == n->b->type->element &&
                   direct_expression(n->a) && direct_expression(n->b);
        if (n->a->type->kind == Y_STR && strcmp(n->op, "==") && strcmp(n->op, "!="))
            return false;
        if (n->type->kind == Y_INT && !direct_i32(n->type)) return false;
        if (n->type->kind == Y_FLOAT) return false;
        if ((n->a->type->kind == Y_INT || n->a->type->kind == Y_FLOAT || n->a->type->kind == Y_STRUCT) &&
            n->a->type != n->b->type) return false;
        return direct_expression(n->a) && direct_expression(n->b) &&
            strcmp(n->op, "<<") && strcmp(n->op, ">>");
    case YN_CONDITIONAL:
        return n->type->kind != Y_ARRAY && direct_expression(n->a) && direct_expression(n->b) && direct_expression(n->c);
    case YN_CALL:
        if (n->op) {
            if (!strcmp(n->op, "statement")) return direct_expression(n->a);
            if (!strcmp(n->op, "append") || !strcmp(n->op, "pop"))
                return direct_array(n->a->a->type) && direct_expression(n->a->a) && direct_arguments(n->body) &&
                       (!n->body.size || direct_stable_rhs(n->body.data[0]));
            return !strcmp(n->op, "cast") && n->body.size == 1 &&
                direct_i32(n->type) && direct_i32(((YNode *)n->body.data[0])->type) && direct_arguments(n->body);
        }
        if (n->type->kind == Y_ARRAY) return false;
        for (size_t i = 0; n->argument_fields && i < n->body.size; ++i)
            if (n->argument_fields[i]) return false;
        if (n->function) {
            if ((!direct_function(n->function) && !direct_builtin(n->function)) ||
                n->function->params.size != n->body.size) return false;
            if (n->function->owner &&
                !(n->function->returns_position ?
                  (n->a->kind == YN_NAME || direct_expression(n->a->a)) :
                  direct_expression(n->a))) return false;
        } else if (!direct_expression(n->a)) return false;
        return direct_arguments(n->body);
    default: return false;
    }
}

/* An indexed store keeps an offset across RHS evaluation. Calls can invalidate that position. */
static bool direct_stable_rhs(YNode *n) {
    if (!n) return true;
    if (n->function || n->kind == YN_CALL) return false;
    for (size_t i = 0; i < n->body.size; ++i)
        if (!direct_stable_rhs(n->body.data[i])) return false;
    return direct_stable_rhs(n->a) && direct_stable_rhs(n->b) && direct_stable_rhs(n->c);
}

static bool direct_statements(YNode *n) {
    if (!n) return true;
    switch (n->kind) {
    case YN_BLOCK:
        for (size_t i = 0; i < n->body.size; ++i)
            if (!direct_statements(n->body.data[i])) return false;
        return true;
    case YN_EMPTY: case YN_IMPORT: case YN_BREAK: case YN_CONTINUE: return true;
    case YN_ALIAS: return direct_type(n->type);
    case YN_TYPE:
        if (direct_struct(n->type)) return true;
        if (!direct_class(n->type)) return false;
        for (size_t i = 0; i < n->type->fields.size; ++i)
            if (!direct_expression(((YParam *)n->type->fields.data[i])->initial)) return false;
        for (size_t i = 0; i < n->type->methods.size; ++i) {
            YFunction *method = n->type->methods.data[i];
            if (!direct_function(method) || !direct_statements(method->body) ||
                (method->returns_position && !direct_position_body(method, method->body))) return false;
        }
        return true;
    case YN_FUNCTION:
        return direct_function(n->function) && direct_statements(n->function->body) &&
            (!n->function->returns_position || direct_position_body(n->function, n->function->body));
    case YN_VARIABLE:
        return direct_type(n->type) && n->type->kind != Y_VOID && n->type->kind != Y_NIL &&
            (!direct_array(n->type) || n->type->shape[0] != -1) &&
            direct_expression(n->a);
    case YN_ASSIGN: {
        if (n->left.size != 1 || n->right.size != 1) return false;
        YNode *left = n->left.data[0];
        if (left->type->kind == Y_ARRAY) return false;
        return
            ((left->kind == YN_INDEX && direct_stable_rhs(n->right.data[0])) ||
             (left->kind == YN_NAME && left->binding) ||
             (left->kind == YN_MEMBER && !left->binding && (direct_class(left->a->type) ||
              (direct_struct(left->a->type) && left->a->kind == YN_NAME && left->a->binding))) ||
            (left->kind == YN_CALL && direct_position_type(left->function))) &&
            direct_expression(left) &&
            direct_expression(n->right.data[0]) &&
            (!strcmp(n->op, "=") || (direct_i32(left->type) &&
                strcmp(n->op, "<<=") && strcmp(n->op, ">>=")));
    }
    case YN_RETURN: return n->right.size <= 1 && direct_arguments(n->right);
    case YN_IF: return direct_expression(n->a) && direct_statements(n->first) &&
        direct_statements(n->second);
    case YN_WHILE: return direct_expression(n->a) && direct_statements(n->first);
    case YN_EACH:
        return n->first->kind == YN_VARIABLE && direct_array(n->a->type) &&
               (n->ref_each || !direct_owns(n->first->type)) &&
               n->first->type == n->a->type->element &&
               direct_expression(n->a) && direct_statements(n->second);
    default: return direct_expression(n);
    }
}

static void direct_c_type(Graph *g, YType *type) {
    switch (type->kind) {
    case Y_VOID: print(g, "void"); break;
    case Y_BOOL: print(g, "bool"); break;
    case Y_INT: print(g, "%sint%d_t", type->sign ? "" : "u", type->bits); break;
    case Y_CHAR: print(g, "uint32_t"); break;
    case Y_FLOAT: print(g, "%s", type->bits == 32 ? "float" : "double"); break;
    case Y_STR: print(g, "Y1DirectStr"); break;
    case Y_ARRAY: print(g, "Y1DirectArray *"); break;
    case Y_CLASS: print(g, "Y1Class_%zu *", lookup(g, type)); break;
    case Y_STRUCT: print(g, "Y1Struct_%zu", lookup(g, type)); break;
    case Y_FUNCTION: print(g, "Y1Fn_%zu", lookup(g, type)); break;
    default: y_fail(g->y, (YLoc){0}, "missing direct C type");
    }
}

static void direct_default(Graph *g, YType *type) {
    if (type->kind == Y_CHAR) {
        print(g, "UINT32_C(0x110000)");
        return;
    }
    print(g, "(");direct_c_type(g, type);print(g, "){");
    if (type->kind != Y_STRUCT) print(g, "0");
    else for (size_t i = 0; i < type->fields.size; ++i) {
        YParam *field = type->fields.data[i];
        if (i) print(g, ", ");
        print(g, ".field_%zu = ", i);direct_default(g, field->type);
    }
    print(g, "}");
}

static void direct_result_type(Graph *g, YType *signature) {
    if (signature->results.size) direct_c_type(g, signature->results.data[0]);
    else print(g, "void");
}

static void direct_function_type(Graph *g, YType *type, bool *emitted) {
    if (!type || type->kind != Y_FUNCTION) return;
    size_t id = lookup(g, type);
    if (emitted[id]) return;
    emitted[id] = true;
    for (size_t i = 0; i < type->params.size; ++i)
        direct_function_type(g, type->params.data[i], emitted);
    if (type->results.size) direct_function_type(g, type->results.data[0], emitted);
    print(g, "typedef ");
    direct_result_type(g, type);
    print(g, " (*Y1Code_%zu)(Y1DirectContext *, void *, bool", id);
    for (size_t i = 0; i < type->params.size; ++i) {
        print(g, ", ");
        direct_c_type(g, type->params.data[i]);
    }
    print(g, ");\ntypedef struct { Y1Code_%zu code; void *receiver; bool readonly; } Y1Fn_%zu;\n", id, id);
}

static const char *direct_symbol(DirectC *c, void *declaration) {
    for (size_t m = 0; m < c->graph->output->modules.size; ++m) {
        YCModule *module = c->graph->output->modules.data[m];
        for (size_t i = 0; i < module->exports.size; ++i) {
            YCExport *entry = module->exports.data[i];
            if (entry->definition == declaration) return entry->symbol;
        }
    }
    return NULL;
}

static void direct_name(DirectC *c, void *declaration) {
    for (DirectTraversal *loop = c->traversal; declaration && loop; loop = loop->parent) {
        if (declaration == loop->binding) { print(c->graph, "(*each_ref%zu)", loop->index); return; }
        if (declaration == loop->view) { print(c->graph, "t%zu", loop->array); return; }
    }
    const char *symbol = direct_symbol(c, declaration);
    if (symbol) print(c->graph, "%s", symbol);
    else print(c->graph, "y1_local_%zu", lookup(c->graph, declaration));
}

static void direct_temp(Graph *g, size_t value) {
    if (value == SIZE_MAX) print(g, "0");
    else print(g, "t%zu", value);
}
static void direct_as(Graph *g, size_t value, YType *from, YType *to) {
    if (to->kind == Y_FUNCTION && (value == SIZE_MAX || from != to)) {
        print(g, "("); direct_c_type(g, to); print(g, "){");
        if (value == SIZE_MAX) print(g, "0");
        else print(g, "t%zu.code, t%zu.receiver, t%zu.readonly", value, value, value);
        print(g, "}");
    } else direct_temp(g, value);
}

static void direct_hold(DirectC *c, size_t value, YType *type, bool adopt) {
    if (value != SIZE_MAX && direct_owns(type))
        print(c->graph, "y1_direct_hold(ctx, t%zu%s, %s);\n", value,
              type->kind == Y_FUNCTION ? ".receiver" : "", adopt ? "true" : "false");
}

static size_t direct_mark(DirectC *c) {
    size_t mark = c->serial++;
    print(c->graph, "size_t m%zu = ctx->temporary_count;\n", mark);
    return mark;
}

static void direct_rewind(DirectC *c, size_t mark) {
    print(c->graph, "y1_direct_rewind(ctx, m%zu);\n", mark);
}

static void direct_check(DirectC *c, YNode *n, const char *condition, const char *message) {
    Graph *g = c->graph;
    print(g, "if (%s) y1_direct_fail(ctx, ", condition);
    text(g, n->token.loc.file);
    print(g, ", %d, %d, ", n->token.loc.line, n->token.loc.column);
    text(g, message);
    print(g, ");\n");
}

static void direct_status(DirectC *c, YNode *n, size_t id) {
    char condition[64];
    snprintf(condition, sizeof(condition), "status%zu != Y1_OK", id);
    print(c->graph, "if (%s) y1_direct_fail(ctx, ", condition);
    text(c->graph, n->token.loc.file);
    print(c->graph, ", %d, %d, y1_error(ctx->runtime));\n",
          n->token.loc.line, n->token.loc.column);
}

static void direct_parameter_name(DirectC *c, YFunction *function, size_t index) {
    YParam *parameter = function->params.data[index];
    if (!strcmp(parameter->name, "_")) print(c->graph, "arg%zu", index);
    else direct_name(c, y_find(function->scope, parameter->name));
}

static void direct_signature(DirectC *c, YFunction *function) {
    Graph *g = c->graph;
    if (!direct_symbol(c, function)) print(g, "static ");
    if (function->returns_position) print(g, "Y1DirectPlace");
    else direct_result_type(g, function->type);
    print(g, " ");
    direct_name(c, function);
    print(g, "(Y1DirectContext *ctx, void *receiver, bool receiver_readonly");
    for (size_t i = 0; i < function->params.size; ++i) {
        YParam *parameter = function->params.data[i];
        print(g, ", ");
        direct_c_type(g, parameter->type);
        print(g, " ");
        direct_parameter_name(c, function, i);
    }
    print(g, ")");
}

static bool direct_is_parameter(DirectC *c, YBinding *binding) {
    if (!c->function || binding->scope != c->function->scope) return false;
    for (size_t i = 0; i < c->function->params.size; ++i) {
        YParam *p = c->function->params.data[i];
        if (!strcmp(p->name, binding->name)) return true;
    }
    return false;
}

static int direct_implicit_field(DirectC *c, YNode *n) {
    if (n->kind != YN_NAME || !c->function || !c->function->owner || !n->binding ||
        ((YBinding *)n->binding)->scope != c->function->owner->scope)
        return -1;
    for (size_t i = 0; i < c->function->owner->fields.size; ++i)
        if (!strcmp(n->name, ((YParam *)c->function->owner->fields.data[i])->name)) return (int)i;
    return -1;
}

static void direct_binding_check(DirectC *c, YNode *n) {
    if (n->binding && ((YBinding *)n->binding)->each_local) return;
    if (direct_is_parameter(c, n->binding)) return;
    char condition[64];
    snprintf(condition, sizeof(condition), "!bound_%zu", lookup(c->graph, n->binding));
    direct_check(c, n, condition, "variable not bound");
}

static void direct_location(DirectC *c, YNode *n) {
    Graph *g = c->graph;
    const char *name = n->name;
    if (!strcmp(name, "this")) {
        print(g, "self");
    } else if (direct_implicit_field(c, n) >= 0) {
        print(g, "self->field_%d", direct_implicit_field(c, n));
    } else if (name[0] != '$') {
        direct_name(c, n->binding);
    } else if (!strcmp(name, "$#")) {
        if (c->function) print(g, "%zu", c->function->params.size);
        else print(g, "ctx->argc");
    } else if (c->function) {
        direct_parameter_name(c, c->function, (size_t)strtoul(name + 1, NULL, 10) - 1);
    } else {
        unsigned long long index = strtoull(name + 1, NULL, 10);
        print(g, "y1_direct_argument(ctx, %" PRIu64 "ull)", (uint64_t)index);
    }
}

static size_t direct_eval(DirectC *, YNode *);

static size_t direct_string_literal(DirectC *c, YText text, YLoc loc) {
    Graph *g = c->graph;
    size_t result = c->serial++;
    size_t units = 0;
    for (size_t at = 0; at < text.size;)
        units += y_decode(g->y, text, &at, loc) > 0xffff ? 2 : 1;
    print(g, "static const struct { uint32_t bytes; uint16_t units[%zu]; } str%zu = {%zu, {",
          units + 1, result, units * 2);
    for (size_t at = 0; at < text.size;) {
        uint32_t scalar = y_decode(g->y, text, &at, loc);
        if (scalar > 0xffff) {
            scalar -= 0x10000;
            print(g, "0x%x, 0x%x, ", (unsigned)(0xd800 + (scalar >> 10)), (unsigned)(0xdc00 + (scalar & 1023)));
        } else print(g, "0x%x, ", (unsigned)scalar);
    }
    print(g, "0}};\nY1DirectStr t%zu = str%zu.units;\n", result, result);
    return result;
}

static void direct_check_receiver(DirectC *c, YNode *n, size_t receiver) {
    char condition[64];
    snprintf(condition, sizeof(condition), "!t%zu", receiver);
    direct_check(c, n, condition, "nil receiver");
}

static bool direct_this(YNode *n) {
    return n->kind == YN_NAME && !strcmp(n->name, "this");
}

static void direct_method_receiver(DirectC *c, YNode *method, size_t receiver) {
    Graph *g = c->graph;
    if (method->kind == YN_MEMBER) {
        print(g, "t%zu, %s", receiver, direct_this(method->a) ? "receiver_readonly" :
              method->a->readonly_path ? "true" : "false");
    } else print(g, "self, receiver_readonly");
}

static size_t direct_new(DirectC *c, YNode *n) {
    Graph *g = c->graph;
    YType *type = n->type;
    size_t *values = y_alloc(g->y, type->fields.size * sizeof(*values));
    for (size_t i = 0; i < type->fields.size; ++i) values[i] = SIZE_MAX;
    for (size_t i = 0; i < n->labels.size; ++i) {
        for (size_t field = 0; field < type->fields.size; ++field) {
            YParam *parameter = type->fields.data[field];
            if (!strcmp(parameter->name, n->labels.data[i])) {
                values[field] = direct_eval(c, n->body.data[i]);
                break;
            }
        }
    }
    YFunction *caller = c->function;
    c->function = NULL;
    for (size_t i = 0; i < type->fields.size; ++i) {
        YParam *field = type->fields.data[i];
        if (values[i] == SIZE_MAX && field->initial) values[i] = direct_eval(c, field->initial);
    }
    c->function = caller;
    size_t result = c->serial++;
    direct_c_type(g, type);
    print(g, " t%zu = y1_direct_new(ctx, sizeof(*t%zu));\n", result, result);
    for (size_t i = 0; i < type->fields.size; ++i) {
        if (values[i] == SIZE_MAX) continue;
        print(g, "t%zu->field_%zu = ", result, i);
        direct_temp(g, values[i]);
        print(g, ";\n");
    }
    direct_hold(c, result, type, true);
    return result;
}

static size_t direct_arithmetic(DirectC *c, YNode *n, const char *op, size_t a, size_t b) {
    Graph *g = c->graph;
    size_t result = c->serial++;
    if (!strcmp(op, "/") || !strcmp(op, "%")) {
        char condition[64];
        snprintf(condition, sizeof(condition), "t%zu == 0", b);
        direct_check(c, n, condition, "division by zero");
    }
    print(g, "int64_t w%zu = (int64_t)", result);
    direct_temp(g, a);
    print(g, " %s (int64_t)", op);
    direct_temp(g, b);
    print(g, ";\n");
    if (g->options->checks & Y_CHECK_OVERFLOW) {
        char condition[96];
        snprintf(condition, sizeof(condition), "w%zu < INT32_MIN || w%zu > INT32_MAX", result, result);
        direct_check(c, n, condition, "integer overflow");
    }
    print(g, "int32_t t%zu = (int32_t)w%zu;\n", result, result);
    return result;
}

static void direct_check_place(DirectC *c, YNode *node, size_t location) {
    char condition[96];
    snprintf(condition, sizeof(condition), "t%zu.owner && !t%zu.owner->references", location, location);
    direct_check(c, node, condition, "invalidated interior binding");
}

static void direct_load_place(DirectC *c, YType *type, size_t location, size_t output) {
    Graph *g = c->graph;
    direct_c_type(g, type);
    print(g, " t%zu = *(", output);
    direct_c_type(g, type);
    print(g, " *)t%zu.address;\n", location);
}

static size_t direct_call(DirectC *c, YNode *n, bool position) {
    Graph *g = c->graph;
    size_t callee = SIZE_MAX;
    size_t receiver = SIZE_MAX;
    bool position_result = direct_position_type(n->function);
    size_t receiver_mark = SIZE_MAX;
    if (position_result && n->function->owner && n->a->kind == YN_MEMBER) {
        if (n->a->a->kind == YN_NAME) receiver_mark = direct_mark(c);
        receiver = direct_eval(c, n->a->a);
        direct_check_receiver(c, n, receiver);
    } else if (!n->function || (n->function->owner && !position_result)) {
        callee = direct_eval(c, n->a);
        char condition[64];
        snprintf(condition, sizeof(condition), "!t%zu.code", callee);
        direct_check(c, n, condition, "call of nil function");
    }
    size_t *arguments = y_alloc(g->y, n->body.size * sizeof(*arguments));
    for (size_t i = 0; i < n->body.size; ++i)
        arguments[i] = direct_eval(c, n->body.data[i]);
    size_t result = c->serial++;
    if (n->function && n->function->builtin) {
        const char *id = n->function->builtin->id;
        bool assertion = !strncmp(id, "global_assert_", 14);
        bool default_message = assertion && n->body.size == 1;
        const char *symbol = default_message ? "y1_assert" : assertion ? "y1_direct_assert" :
            !strcmp(id, "global_out_i32") ? "y1_io_out_i32" : "y1_direct_out";
        print(g, "Y1Status status%zu = %s(ctx->runtime", result, symbol);
        for (size_t i = 0; i < n->body.size; ++i) {
            print(g, ", ");
            direct_temp(g, arguments[i]);
        }
        if (default_message) print(g, ", (Y1String){\"assertion failed\", 16}");
        print(g, ");\n");
        direct_status(c, n, result);
        return SIZE_MAX;
    }
    if (position_result) print(g, "Y1DirectPlace t%zu = ", result);
    else if (n->type->kind != Y_VOID) {
        direct_c_type(g, n->type);
        print(g, " t%zu = ", result);
    }
    if (callee == SIZE_MAX) {
        direct_name(c, n->function);
        print(g, "(ctx, ");
        if (position_result && n->function->owner) direct_method_receiver(c, n->a, receiver);
        else print(g, "NULL, false");
    } else print(g, "t%zu.code(ctx, t%zu.receiver, t%zu.readonly", callee, callee, callee);
    YType *signature = n->function ? n->function->type : n->a->type;
    for (size_t i = 0; i < n->body.size; ++i) {
        YNode *argument = n->body.data[i];
        print(g, ", ");
        direct_as(g, arguments[i], argument->type, signature->params.data[i]);
    }
    print(g, ");\n");
    if (position_result) {
        if (receiver_mark != SIZE_MAX) direct_rewind(c, receiver_mark);
        direct_check_place(c, n, result);
        if (position) return result;
        size_t loaded = c->serial++;
        direct_load_place(c, n->type, result, loaded);
        print(g, "y1_direct_unpin(ctx, t%zu.owner);\n", result);
        return loaded;
    }
    direct_hold(c, result, n->type, true);
    return n->type->kind == Y_VOID ? SIZE_MAX : result;
}

static void direct_array_data(Graph *g, YType *type, size_t array) {
    print(g, "(("); direct_c_type(g, type->element); print(g, " *)t%zu->data)", array);
}

static void direct_array_reference_loop(Graph *g, YType *type, size_t array, const char *operation) {
    print(g, "for (size_t item = 0; item < t%zu->size; ++item) {\ny1_direct_%s(", array, operation);
    if (!strcmp(operation, "release")) print(g, "ctx, ");
    direct_array_data(g, type, array);print(g, "[item]);\n}\n");
}

static void direct_array_store(DirectC *c, YNode *site, YType *type, size_t array, size_t value) {
    Graph *g = c->graph;
    print(g, "if (t%zu != t%zu) {\n", array, value);
    if (type->shape[0] == -2) {
        char active[64];
        snprintf(active, sizeof(active), "t%zu->traversals != 0", array);
        direct_check(c, site, active, "structure change during array traversal");
        print(g, "if (!y1_direct_array_reserve(ctx, t%zu, t%zu->size, sizeof(", array, value);
        direct_c_type(g, type->element);
        print(g, "))) y1_direct_fail(ctx, ");text(g, site->token.loc.file);
        print(g, ", %d, %d, \"array allocation failed\");\n", site->token.loc.line, site->token.loc.column);
    } else {
        char condition[96];
        snprintf(condition, sizeof(condition), "t%zu->size != t%zu->%s",
                 value, array, type->shape[0] == -1 ? "size" : "capacity");
        direct_check(c, site, condition, "array shape mismatch");
    }
    if (direct_class(type->element)) {
        direct_array_reference_loop(g, type, value, "retain");
        direct_array_reference_loop(g, type, array, "release");
    }
    print(g, "if (t%zu->size) memmove(t%zu->data, t%zu->data, t%zu->size * sizeof(", value, array, value, value);
    direct_c_type(g, type->element);print(g, "));\nt%zu->size = t%zu->size;\n}\n", array, value);
}

static size_t direct_array_index(DirectC *c, YNode *n, size_t array) {
    size_t index = direct_eval(c, n->body.data[0]);
    size_t result = c->serial++;
    print(c->graph, "int64_t i%zu = t%zu;\nif (i%zu < 0) i%zu += (int64_t)t%zu->size;\n",
          result, index, result, result, array);
    if (c->graph->options->checks & Y_CHECK_BOUNDS) {
        char condition[128];
        snprintf(condition, sizeof(condition), "i%zu < 0 || (size_t)i%zu >= t%zu->size", result, result, array);
        direct_check(c, n, condition, "array index out of bounds");
    }
    return result;
}

static size_t direct_array_expression(DirectC *c, YNode *n) {
    Graph *g = c->graph;
    size_t result = c->serial++;
    if (n->kind == YN_ARRAY) {
        size_t count = n->body.size;
        size_t *values = y_alloc(g->y, count * sizeof(*values));
        for (size_t i = 0; i < count; ++i) values[i] = direct_eval(c, n->body.data[i]);
        direct_c_type(g, n->type->element);
        print(g, " items%zu[%zu] = {", result, count ? count : 1);
        if (!count) print(g, "0");
        for (size_t i = 0; i < count; ++i) {
            if (i) print(g, ", ");
            direct_temp(g, values[i]);
        }
        print(g, "};\nY1DirectArray literal%zu = {items%zu, %zu, %zu};\n"
                 "Y1DirectArray *t%zu = &literal%zu;\n", result, result, count, count, result, result);
        return result;
    }
    if (n->kind == YN_INDEX) {
        size_t array = direct_eval(c, n->a);
        size_t index = direct_array_index(c, n, array);
        direct_c_type(g, n->type); print(g, " t%zu = ", result);
        direct_array_data(g, n->a->type, array); print(g, "[i%zu];\n", index);
        direct_hold(c, result, n->type, false);
        return result;
    }
    if (n->kind == YN_MEMBER) {
        size_t array = direct_eval(c, n->a);
        print(g, "int32_t t%zu = (int32_t)t%zu->size;\n", result, array);
        return result;
    }
    YNode *receiver = n->a->a;
    size_t array = direct_eval(c, receiver);
    if (!strcmp(n->op, "append")) {
        size_t value = direct_eval(c, n->body.data[0]);
        char active[64];
        snprintf(active, sizeof(active), "t%zu->traversals != 0", array);
        direct_check(c, n, active, "structure change during array traversal");
        print(g, "if (!y1_direct_array_reserve(ctx, t%zu, t%zu->size + 1, sizeof(", array, array);
        direct_c_type(g, receiver->type->element);
        print(g, "))) y1_direct_fail(ctx, ");text(g, n->token.loc.file);
        print(g, ", %d, %d, \"array allocation failed\");\n", n->token.loc.line, n->token.loc.column);
        if (direct_class(receiver->type->element)) {
            print(g, "y1_direct_retain(");direct_temp(g, value);print(g, ");\n");
        }
        direct_array_data(g, receiver->type, array);
        print(g, "[t%zu->size++] = ", array);direct_temp(g, value);print(g, ";\n");
        return SIZE_MAX;
    }
    char condition[64];
    snprintf(condition, sizeof(condition), "t%zu->traversals != 0", array);
    direct_check(c, n, condition, "structure change during array traversal");
    snprintf(condition, sizeof(condition), "!t%zu->size", array);
    direct_check(c, n, condition, "pop from empty array");
    direct_c_type(g, n->type); print(g, " t%zu = ", result);
    direct_array_data(g, receiver->type, array);print(g, "[--t%zu->size];\n", array);
    direct_hold(c, result, n->type, true);
    return result;
}

static bool direct_custom_equal(YType *type) {
    return type->kind == Y_STR || type->kind == Y_STRUCT;
}

static void direct_equal_name(Graph *g, YType *type) {
    if (type->kind == Y_STR) print(g, "y1_direct_string_equal");
    else print(g, "y1_struct_equal_%zu", lookup(g, type));
}

static size_t direct_eval(DirectC *c, YNode *n) {
    Graph *g = c->graph;
    if (n->type->kind == Y_NIL) return SIZE_MAX;
    if (n->kind == YN_LITERAL && n->type->kind == Y_STR)
        return direct_string_literal(c, n->literal_value->text, n->token.loc);
    if (n->kind == YN_NAME && !strcmp(n->name, "$0")) {
        const char *entry = c->function ? c->function->name : g->y->entry;
        return direct_string_literal(c, (YText){(char *)entry, strlen(entry)}, n->token.loc);
    }
    if (direct_length(n) && n->a->type->kind == Y_STR) {
        size_t source = direct_eval(c, n->a), result = c->serial++;
        print(g, "int32_t t%zu = (int32_t)y1_direct_string_length(t%zu);\n", result, source);
        return result;
    }
    if (n->kind == YN_NEW) return direct_new(c, n);
    if (n->kind == YN_RECORD) {
        size_t result = c->serial++;
        direct_c_type(g, n->type);print(g, " t%zu = ", result);direct_default(g, n->type);print(g, ";\n");
        for (size_t i = 0; i < n->labels.size; ++i) {
            size_t value = direct_eval(c, n->body.data[i]);
            for (size_t j = 0; j < n->type->fields.size; ++j) {
                YParam *field = n->type->fields.data[j];
                if (!strcmp(field->name, n->labels.data[i])) {
                    print(g, "t%zu.field_%zu = t%zu;\n", result, j, value);
                    break;
                }
            }
        }
        return result;
    }
    if (n->kind == YN_CALL && !n->op) return direct_call(c, n, false);
    if (n->kind == YN_CALL && !strcmp(n->op, "statement")) return direct_eval(c, n->a);
    if (n->kind == YN_ARRAY || n->kind == YN_INDEX ||
        (n->kind == YN_MEMBER && !n->binding && direct_array(n->a->type)) ||
        (n->kind == YN_CALL && (!strcmp(n->op, "append") || !strcmp(n->op, "pop"))))
        return direct_array_expression(c, n);
    size_t result = c->serial++;
    if (n->kind == YN_BINARY || n->kind == YN_CONDITIONAL) {
        size_t a = direct_eval(c, n->a);
        if (n->kind == YN_CONDITIONAL || !strcmp(n->op, "&&") || !strcmp(n->op, "||")) {
            direct_c_type(g, n->type);
            print(g, " t%zu;\nif (t%zu) {\n", result, a);
            size_t yes = n->kind == YN_CONDITIONAL || !strcmp(n->op, "&&") ? direct_eval(c, n->b) : a;
            print(g, "t%zu = ", result); direct_as(g, yes, n->b->type, n->type);
            print(g, ";\n} else {\n");
            size_t no = n->kind == YN_CONDITIONAL ? direct_eval(c, n->c) :
                !strcmp(n->op, "||") ? direct_eval(c, n->b) : a;
            print(g, "t%zu = ", result);
            direct_as(g, no, n->kind == YN_CONDITIONAL ? n->c->type : n->b->type, n->type);
            print(g, ";\n}\n");
            return result;
        }
        size_t b = direct_eval(c, n->b);
        if (n->type->kind == Y_INT) return direct_arithmetic(c, n, n->op, a, b);
        if (direct_array(n->a->type)) {
            YType *element = n->a->type->element;
            print(g, "bool t%zu = t%zu->size == t%zu->size;\n"
                     "for (size_t equal%zu = 0; t%zu && equal%zu < t%zu->size; ++equal%zu) {\n"
                     "t%zu = ", result, a, b, result, result, result, a, result, result);
            bool custom = direct_custom_equal(element) || element->kind == Y_CLASS;
            if (element->kind == Y_CLASS) print(g, "y1_class_equal_%zu(", lookup(g, element));
            else if (custom) {direct_equal_name(g, element);print(g, "(");}
            direct_array_data(g, n->a->type, a);print(g, "[equal%zu]", result);
            print(g, custom ? ", " : " == ");
            direct_array_data(g, n->b->type, b);print(g, "[equal%zu]", result);
            if (custom) print(g, ")");
            print(g, ";\n}\n");
            if (!strcmp(n->op, "!=")) print(g, "t%zu = !t%zu;\n", result, result);
            return result;
        }
        print(g, "bool t%zu = ", result);
        if (direct_custom_equal(n->a->type)) {
            if (!strcmp(n->op, "!=")) print(g, "!");
            direct_equal_name(g, n->a->type);print(g, "(t%zu, t%zu)", a, b);
        } else if (n->a->type->kind == Y_FUNCTION || n->b->type->kind == Y_FUNCTION) {
            if (a == SIZE_MAX || b == SIZE_MAX)
                print(g, "t%zu.code %s NULL", a == SIZE_MAX ? b : a, n->op);
            else print(g, "%s(t%zu.code == t%zu.code && t%zu.receiver == t%zu.receiver)",
                       !strcmp(n->op, "!=") ? "!" : "", a, b, a, b);
        } else if (n->a->type->kind == Y_CLASS && n->b->type->kind == Y_CLASS) {
            print(g, "%sy1_class_equal_%zu(t%zu, t%zu)",
                  !strcmp(n->op, "!=") ? "!" : "", lookup(g, n->a->type), a, b);
        } else {
            direct_temp(g, a);print(g, " %s ", n->op);direct_temp(g, b);
        }
        print(g, ";\n");
        return result;
    }
    if ((!n->function && n->kind == YN_MEMBER && n->binding) ||
        (n->kind == YN_NAME && !n->function && n->name[0] != '$' &&
         !direct_this(n) && direct_implicit_field(c, n) < 0))
        direct_binding_check(c, n);
    if (n->kind == YN_MEMBER && !n->binding && direct_struct(n->a->type) &&
        n->a->kind == YN_NAME && n->a->binding) {
        direct_binding_check(c, n->a);
        direct_c_type(g, n->type);
        print(g, " t%zu = ", result);
        direct_location(c, n->a);
        print(g, ".field_%d;\n", n->field);
        return result;
    }
    size_t input = SIZE_MAX;
    if (n->kind == YN_UNARY) input = direct_eval(c, n->a);
    if (n->kind == YN_CALL) input = direct_eval(c, n->body.data[0]);
    if (n->kind == YN_MEMBER && !n->binding && (!n->function || n->function->owner)) {
        input = direct_eval(c, n->a);
        if (!direct_struct(n->a->type)) direct_check_receiver(c, n, input);
    }
    if (n->kind == YN_UNARY && !strcmp(n->op, "-")) {
        if (g->options->checks & Y_CHECK_OVERFLOW) {
            char condition[64];
            snprintf(condition, sizeof(condition), "t%zu == INT%d_MIN", input, n->type->bits);
            direct_check(c, n, condition, "integer overflow");
        }
        direct_c_type(g, n->type);print(g, " t%zu = (", result);direct_c_type(g, n->type);
        print(g, ")(UINT64_C(0) - (uint64_t)t%zu);\n", input);
        return result;
    }
    direct_c_type(g, n->type);
    print(g, " t%zu = ", result);
    if (n->function && (n->kind == YN_NAME || n->kind == YN_MEMBER)) {
        print(g, "("); direct_c_type(g, n->type); print(g, "){");
        direct_name(c, n->function);
        print(g, ", ");
        if (n->function->owner) direct_method_receiver(c, n, input);
        else print(g, "NULL, false");
        print(g, "};\n");
        direct_hold(c, result, n->type, false);
        return result;
    }
    switch (n->kind) {
    case YN_LITERAL:
        if (n->type->kind == Y_BOOL) {
            print(g, "%s", n->literal_value->boolean ? "true" : "false");
        } else if (n->type->kind == Y_CHAR) {
            print(g, "UINT32_C(%" PRIu32 ")", n->literal_value->character);
        } else if (n->type->kind == Y_FLOAT) {
            print(g, "%a%s", n->literal_value->real, n->type->bits == 32 ? "f" : "");
        } else {
            YInt value = n->literal_value->integer;
            uint64_t magnitude = value.words[0] | (uint64_t)value.words[1] << 32;
            if (!n->type->sign) print(g, "UINT64_C(%" PRIu64 ")", magnitude);
            else if (value.negative && magnitude == UINT64_C(1) << 63) print(g, "INT64_MIN");
            else print(g, "%sINT64_C(%" PRIu64 ")", value.negative ? "-" : "", magnitude);
        }
        break;
    case YN_NAME:
        direct_location(c, n);
        break;
    case YN_MEMBER:
        if (n->binding) direct_name(c, n->binding);
        else print(g, "t%zu%sfield_%d", input, direct_struct(n->a->type) ? "." : "->", n->field);
        break;
    case YN_UNARY: print(g, "%s t%zu", n->op, input); break;
    case YN_CALL:
        print(g, "(");direct_c_type(g, n->type);print(g, ")t%zu", input);
        break;
    default: y_fail(g->y, n->token.loc, "missing direct C expression");
    }
    print(g, ";\n");
    direct_hold(c, result, n->type, false);
    return result;
}

static void direct_set(DirectC *c, YBinding *binding, size_t value, YType *from) {
    Graph *g = c->graph;
    if (direct_owns(binding->type)) {
        const char *member = binding->type->kind == Y_FUNCTION ? ".receiver" : "";
        if (value != SIZE_MAX)
            print(g, "y1_direct_retain(t%zu%s);\n", value, member);
        print(g, "y1_direct_release(ctx, ");
        direct_name(c, binding);
        print(g, "%s);\n", member);
    }
    direct_name(c, binding);
    print(g, " = ");
    direct_as(g, value, from, binding->type);
    print(g, ";\n");
}

static void direct_cleanup(DirectC *c) {
    Graph *g = c->graph;
    YEnv *scope = c->function->scope;
    for (DirectTraversal *loop = c->traversal; loop; loop = loop->parent)
        print(g, "--t%zu->traversals;\n", loop->array);
    for (size_t i = 0; i < g->size; ++i) {
        if (g->objects[i].kind != CN) continue;
        YNode *n = g->objects[i].pointer;
        if (n->kind != YN_VARIABLE || !n->binding || ((YBinding *)n->binding)->scope != scope ||
            ((YBinding *)n->binding)->each_local) continue;
        if (direct_array(n->type) && direct_class(n->type->element)) {
            size_t array = c->serial++;
            print(g, "Y1DirectArray *t%zu = ", array);direct_name(c, n->binding);print(g, ";\n");
            direct_array_reference_loop(g, n->type, array, "release");
        }
        if (direct_array(n->type) && n->type->shape[0] == -2) {
            print(g, "y1_free(ctx->runtime, ");direct_name(c, n->binding);print(g, "->data);\n");
        }
        if (!direct_owns(n->type)) continue;
        print(g, "y1_direct_release(ctx, "); direct_name(c, n->binding);
        print(g, "%s);\n", n->type->kind == Y_FUNCTION ? ".receiver" : "");
    }
    for (size_t i = 0; i < c->function->params.size; ++i) {
        YParam *parameter = c->function->params.data[i];
        if (!direct_owns(parameter->type)) continue;
        print(g, "y1_direct_release(ctx, "); direct_parameter_name(c, c->function, i);
        print(g, "%s);\n", parameter->type->kind == Y_FUNCTION ? ".receiver" : "");
    }
}

typedef struct {
    int field;
    size_t receiver;
    size_t location;
    bool pinned;
    bool readonly;
    bool check_self;
} DirectPlace;

static DirectPlace direct_place(DirectC *c, YNode *left) {
    DirectPlace place = { .field = direct_implicit_field(c, left), .receiver = SIZE_MAX,
                          .location = SIZE_MAX, .check_self = true };
    if (left->kind == YN_CALL) {
        place.location = direct_call(c, left, true);
        return place;
    }
    if (left->kind != YN_MEMBER) return place;
    YNode *base = left->a;
    place.field = left->field;
    place.readonly = left->readonly_path;
    place.check_self = direct_this(base);
    place.pinned = base->kind == YN_NAME;
    if (place.pinned) {
        if (!direct_this(base) && base->name[0] != '$') direct_binding_check(c, base);
        place.receiver = c->serial++;
        direct_c_type(c->graph, base->type);
        print(c->graph, " t%zu = ", place.receiver);
        direct_location(c, base);
        print(c->graph, ";\n");
    } else place.receiver = direct_eval(c, base);
    direct_check_receiver(c, left, place.receiver);
    if (place.pinned) print(c->graph, "y1_direct_pin(t%zu);\n", place.receiver);
    return place;
}

static void direct_field_place(Graph *g, DirectPlace place, YType *type) {
    if (place.location != SIZE_MAX) {
        print(g, "*("); direct_c_type(g, type); print(g, " *)t%zu.address", place.location);
        return;
    }
    if (place.receiver == SIZE_MAX) print(g, "self");
    else direct_temp(g, place.receiver);
    print(g, "->field_%d", place.field);
}

static size_t direct_return_place(DirectC *c, YNode *value) {
    Graph *g = c->graph;
    DirectPlace place = direct_place(c, value);
    if (place.location != SIZE_MAX) {
        if (c->function->result_readonly) print(g, "t%zu.readonly = true;\n", place.location);
        return place.location;
    }
    size_t result = c->serial++;
    if (place.field < 0) {
        direct_binding_check(c, value);
        print(g, "Y1DirectPlace t%zu = {&", result);
        direct_name(c, value->binding);
        print(g, ", NULL, %s};\n", c->function->result_readonly || value->readonly_path ? "true" : "false");
    } else {
        if (place.receiver == SIZE_MAX) print(g, "y1_direct_pin(self);\n");
        print(g, "Y1DirectPlace t%zu = {&", result);
        direct_field_place(g, place, value->type);
        print(g, ", ");
        if (place.receiver == SIZE_MAX) print(g, "(Y1DirectObject *)self");
        else print(g, "(Y1DirectObject *)t%zu", place.receiver);
        print(g, ", %s};\n", c->function->result_readonly || place.readonly ? "true" :
              place.check_self ? "receiver_readonly" : "false");
    }
    return result;
}

static void direct_statement(DirectC *c, YNode *n) {
    if (!n) return;
    Graph *g = c->graph;
    source_line(g, n->token.loc);
    switch (n->kind) {
    case YN_BLOCK:
        for (size_t i = 0; i < n->body.size; ++i) direct_statement(c, n->body.data[i]);
        break;
    case YN_EMPTY: case YN_FUNCTION: case YN_ALIAS: case YN_TYPE: break;
    case YN_IMPORT: {
        size_t unit = import_unit(g, n->module);
        if (unit != SIZE_MAX) {
            YCModule *module = g->output->modules.data[unit];
            print(g, "%s__module_main(ctx);\n", module->symbol);
        }
        break;
    }
    case YN_VARIABLE: {
        size_t mark = direct_mark(c);
        if (direct_array(n->type)) {
            size_t array = c->serial++;
            print(g, "Y1DirectArray *t%zu = ", array);direct_name(c, n->binding);print(g, ";\n");
            bool dynamic = n->type->shape[0] == -2;
            if (n->a) {
                direct_array_store(c, n, n->type, array, direct_eval(c, n->a));
            } else {
                if (direct_class(n->type->element)) direct_array_reference_loop(g, n->type, array, "release");
                if (dynamic) print(g, "t%zu->size = 0;\n", array);
                else {
                    print(g, "t%zu->size = t%zu->capacity;\nfor (size_t item = 0; item < t%zu->size; ++item) {\n",
                          array, array, array);
                    direct_array_data(g, n->type, array);print(g, "[item] = ");
                    direct_default(g, n->type->element);print(g, ";\n}\n");
                }
            }
        } else if (n->a || direct_owns(n->type)) {
            size_t value = n->a ? direct_eval(c, n->a) : SIZE_MAX;
            direct_set(c, n->binding, value, n->a ? n->a->type : n->type);
        } else {
            direct_name(c, n->binding);print(g, " = ");direct_default(g, n->type);print(g, ";\n");
        }
        print(g, "bound_%zu = true;\n", lookup(g, n->binding));
        direct_rewind(c, mark);
        break;
    }
    case YN_ASSIGN: {
        YNode *left = n->left.data[0];
        YNode *right = n->right.data[0];
        size_t mark = direct_mark(c);
        if (left->kind == YN_MEMBER && direct_struct(left->a->type)) {
            direct_binding_check(c, left->a);
            size_t old = strcmp(n->op, "=") ? direct_eval(c, left) : SIZE_MAX;
            size_t value = direct_eval(c, right);
            if (old != SIZE_MAX) {
                char op[2] = {n->op[0], 0};
                value = direct_arithmetic(c, n, op, old, value);
            }
            direct_location(c, left->a);
            print(g, ".field_%d = ", left->field);direct_temp(g, value);print(g, ";\n");
            direct_rewind(c, mark);
            break;
        }
        if (left->kind == YN_INDEX) {
            size_t array = direct_eval(c, left->a);
            size_t index = direct_array_index(c, left, array);
            size_t old = SIZE_MAX;
            if (strcmp(n->op, "=")) {
                old = c->serial++;
                print(g, "int32_t t%zu = ", old);direct_array_data(g, left->a->type, array);
                print(g, "[i%zu];\n", index);
            }
            size_t value = direct_eval(c, right);
            if (old != SIZE_MAX) {
                char op[2] = {n->op[0], 0};
                value = direct_arithmetic(c, n, op, old, value);
            }
            if (direct_class(left->type)) {
                print(g, "y1_direct_retain(");direct_temp(g, value);print(g, ");\ny1_direct_release(ctx, ");
                direct_array_data(g, left->a->type, array);print(g, "[i%zu]);\n", index);
            }
            direct_array_data(g, left->a->type, array);print(g, "[i%zu] = ", index);
            direct_temp(g, value);print(g, ";\n");
            direct_rewind(c, mark);
            break;
        }
        DirectPlace place = direct_place(c, left);
        bool compound = strcmp(n->op, "=") != 0;
        size_t old = SIZE_MAX;
        if (place.field < 0 && place.location == SIZE_MAX) {
            if (compound) old = direct_eval(c, left);
            else direct_binding_check(c, left);
        } else if (compound) {
            old = c->serial++;
            direct_c_type(g, left->type);
            print(g, " t%zu = ", old); direct_field_place(g, place, left->type); print(g, ";\n");
        }
        size_t value = direct_eval(c, right);
        if (compound) {
            char op[2] = {n->op[0], 0};
            value = direct_arithmetic(c, n, op, old, value);
        }
        if (place.location != SIZE_MAX) {
            direct_check_place(c, left, place.location);
            char condition[96];
            snprintf(condition, sizeof(condition), "t%zu.readonly", place.location);
            direct_check(c, left, condition, "write through const binding");
            direct_field_place(g, place, left->type);
            print(g, " = "); direct_temp(g, value); print(g, ";\n");
            print(g, "y1_direct_unpin(ctx, t%zu.owner);\n", place.location);
        } else if (place.field < 0) {
            direct_set(c, left->binding, value, right->type);
        } else {
            if (place.pinned) {
                char condition[96];
                snprintf(condition, sizeof(condition), "!t%zu->lifetime.references", place.receiver);
                direct_check(c, left, condition, "invalidated interior binding");
            }
            if (place.readonly || place.check_self)
                direct_check(c, left, place.readonly ? "true" : "receiver_readonly", "write through const binding");
            direct_field_place(g, place, left->type);
            print(g, " = "); direct_temp(g, value); print(g, ";\n");
            if (place.pinned) print(g, "y1_direct_unpin(ctx, t%zu);\n", place.receiver);
        }
        direct_rewind(c, mark);
        break;
    }
    case YN_IF: {
        size_t mark = direct_mark(c);
        size_t condition = direct_eval(c, n->a);
        direct_rewind(c, mark);
        print(g, "if (t%zu) {\n", condition);
        direct_statement(c, n->first);
        print(g, "} else {\n");
        direct_statement(c, n->second);
        print(g, "}\n");
        break;
    }
    case YN_WHILE: {
        print(g, "for (;;) {\n");
        size_t mark = direct_mark(c);
        size_t condition = direct_eval(c, n->a);
        direct_rewind(c, mark);
        print(g, "if (!t%zu) break;\n", condition);
        direct_statement(c, n->first);
        print(g, "}\n");
        break;
    }
    case YN_EACH: {
        size_t array = direct_eval(c, n->a);
        size_t index = c->serial++;
        YNode *target = n->first;
        if (!n->ref_each) direct_statement(c, target);
        print(g, "++t%zu->traversals;\nsize_t count%zu = t%zu->size;\n"
                 "for (size_t each%zu = 0; each%zu < count%zu; ++each%zu) {\n",
              array, index, array, index, index, index, index);
        if (n->ref_each) {
            direct_c_type(g, target->type);
            print(g, "%s *each_ref%zu = &", ((YBinding *)target->binding)->readonly ? " const" : "", index);
        } else {
            direct_name(c, target->binding);print(g, " = ");
        }
        direct_array_data(g, n->a->type, array);print(g, "[each%zu];\n", index);
        if (!n->ref_each) print(g, "bound_%zu = true;\n", lookup(g, target->binding));
        DirectTraversal loop = {.parent=c->traversal, .binding=n->ref_each ? target->binding : NULL,
                                .view=n->b ? n->b->binding : NULL, .index=index, .array=array};
        c->traversal = &loop;
        direct_statement(c, n->second);
        c->traversal = loop.parent;
        print(g, "}\n--t%zu->traversals;\n", array);
        break;
    }
    case YN_RETURN: {
        size_t mark = direct_mark(c);
        YNode *value = n->right.size ? n->right.data[0] : NULL;
        bool position = c->function->returns_position;
        size_t result = position ? direct_return_place(c, value) :
            value ? direct_eval(c, value) : SIZE_MAX;
        if (!position && value && result != SIZE_MAX && direct_owns(value->type))
            print(g, "y1_direct_retain(t%zu%s);\n", result, value->type->kind == Y_FUNCTION ? ".receiver" : "");
        direct_rewind(c, mark);
        direct_cleanup(c);
        if (position) direct_check_place(c, value, result);
        print(g, "--ctx->depth;\nreturn");
        if (value) {
            print(g, " ");
            if (position) direct_temp(g, result);
            else direct_as(g, result, value->type, c->function->results.data[0]);
        }
        print(g, ";\n");
        break;
    }
    case YN_BREAK: print(g, "break;\n"); break;
    case YN_CONTINUE: print(g, "continue;\n"); break;
    default: {
        size_t mark = direct_mark(c);
        direct_eval(c, n);
        direct_rewind(c, mark);
        break;
    }
    }
}

static void direct_storage(DirectC *c, YEnv *scope) {
    Graph *g = c->graph;
    for (size_t i = 0; i < g->size; ++i) {
        if (g->objects[i].kind != CN) continue;
        YNode *node = g->objects[i].pointer;
        if (node->kind != YN_VARIABLE || !node->binding) continue;
        YBinding *binding = node->binding;
        if (binding->scope != scope) continue;
        size_t id = lookup(g, binding);
        const char *local = c->function ? "" : "static ";
        if (direct_array(binding->type)) {
            int64_t count = binding->type->shape[0];
            if (count >= 0) {
                print(g, "%s", local);direct_c_type(g, binding->type->element);
                print(g, " array_data_%zu[%" PRId64 "];\n", id, count ? count : 1);
                print(g, "%sY1DirectArray array_%zu = {array_data_%zu, 0, %" PRId64 "};\n", local, id, id, count);
            } else print(g, "%sY1DirectArray array_%zu = {0};\n", local, id);
        }
        if (!c->function && !direct_symbol(c, binding)) print(g, "static ");
        direct_c_type(g, binding->type);
        print(g, " ");direct_name(c, binding);
        if (direct_array(binding->type)) print(g, " = &array_%zu;\n", id);
        else print(g, " = {0};\n");
        print(g, "%sbool bound_%zu = false;\n",
              c->function || direct_symbol(c, binding) ? "" : "static ", lookup(g, binding));
    }
}

static void direct_class_layout(Graph *g, YType *type) {
    size_t id = lookup(g, type);
    print(g, "struct Y1Class_%zu {\n    Y1DirectObject lifetime;\n", id);
    for (size_t i = 0; i < type->fields.size; ++i) {
        print(g, "    ");
        direct_c_type(g, ((YParam *)type->fields.data[i])->type);
        print(g, " field_%zu;\n", i);
    }
    print(g, "};\nstatic bool y1_class_equal_%zu(Y1Class_%zu *a, Y1Class_%zu *b) {\n", id, id, id);
    print(g, "    if (a == b) return true;\n    if (!a || !b) return false;\n");
    for (size_t i = 0; i < type->fields.size; ++i) {
        YParam *field = type->fields.data[i];
        if (field->type->kind == Y_STR)
            print(g, "    if (!y1_direct_string_equal(a->field_%zu, b->field_%zu)) return false;\n", i, i);
        else print(g, "    if (a->field_%zu != b->field_%zu) return false;\n", i, i);
    }
    print(g, "    return true;\n}\n");
}

static void direct_struct_layout(Graph *g, YType *type, bool *emitted) {
    size_t id = lookup(g, type);
    if (emitted[id]) return;
    emitted[id] = true;
    for (size_t i = 0; i < type->fields.size; ++i) {
        YParam *field = type->fields.data[i];
        if (direct_struct(field->type)) direct_struct_layout(g, field->type, emitted);
    }
    print(g, "typedef struct {\n");
    for (size_t i = 0; i < type->fields.size; ++i) {
        YParam *field = type->fields.data[i];
        direct_c_type(g, field->type);print(g, " field_%zu;\n", i);
    }
    print(g, "} Y1Struct_%zu;\nstatic bool y1_struct_equal_%zu(Y1Struct_%zu a, Y1Struct_%zu b) {\nreturn true", id, id, id, id);
    for (size_t i = 0; i < type->fields.size; ++i) {
        YParam *field = type->fields.data[i];
        print(g, " && ");
        if (direct_custom_equal(field->type)) {
            direct_equal_name(g, field->type);print(g, "(a.field_%zu, b.field_%zu)", i, i);
        } else print(g, "a.field_%zu == b.field_%zu", i, i);
    }
    print(g, ";\n}\n");
}

static void direct_runtime_header(Graph *g) {
    fputs(
        "typedef const uint16_t *Y1DirectStr;\n"
        "typedef struct { size_t references, pins; } Y1DirectObject;\n"
        "typedef struct { void *data; size_t size, capacity, traversals; } Y1DirectArray;\n"
        "typedef struct { void *address; Y1DirectObject *owner; bool readonly; } Y1DirectPlace;\n"
        "typedef struct {\n"
        "    Y1Context *runtime;\n"
        "    int argc;\n"
        "    char **argv;\n"
        "    unsigned depth;\n"
        "    Y1DirectObject **temporaries;\n"
        "    size_t temporary_count, temporary_capacity;\n"
        "    Y1DirectStr *arguments;\n"
        "} Y1DirectContext;\n"
        "static bool y1_direct_array_reserve(Y1DirectContext *ctx, Y1DirectArray *array, size_t size, size_t stride) {\n"
        "    if (size <= array->capacity) return true;\n"
        "    size_t maximum = SIZE_MAX / stride;\n"
        "    if (maximum > INT32_MAX) maximum = INT32_MAX;\n"
        "    if (size > maximum) return false;\n"
        "    size_t capacity = array->capacity ? array->capacity : 4;\n"
        "    if (capacity > maximum / 2) capacity = maximum;\n"
        "    else capacity *= 2;\n"
        "    if (capacity < size) capacity = size;\n"
        "    void *data = y1_alloc(ctx->runtime, capacity * stride);\n"
        "    if (!data) return false;\n"
        "    if (array->size) memcpy(data, array->data, array->size * stride);\n"
        "    y1_free(ctx->runtime, array->data);\n"
        "    array->data = data;\n"
        "    array->capacity = capacity;\n"
        "    return true;\n"
        "}\n"
        "static _Noreturn void y1_direct_fail(Y1DirectContext *ctx, const char *file, int line, int column, const char *message) {\n"
        "    fprintf(stderr, \"%s:%d:%d: error: %s\\n\", file, line, column, message);\n"
        "    free(ctx->temporaries);\n"
        "    y1_context_destroy(ctx->runtime);\n"
        "    exit(1);\n"
        "}\n"
        "static void *y1_direct_new(Y1DirectContext *ctx, size_t bytes) {\n"
        "    Y1DirectObject *object = y1_alloc(ctx->runtime, bytes);\n"
        "    if (!object) y1_direct_fail(ctx, \"<runtime>\", 0, 0, y1_error(ctx->runtime));\n"
        "    *object = (Y1DirectObject){1, 0};\n"
        "    return object;\n"
        "}\n"
        "static void y1_direct_retain(void *reference) {\n"
        "    Y1DirectObject *object = reference;\n"
        "    if (object) ++object->references;\n"
        "}\n"
        "static void y1_direct_release(Y1DirectContext *ctx, void *reference) {\n"
        "    Y1DirectObject *object = reference;\n"
        "    if (object && !--object->references && !object->pins) y1_free(ctx->runtime, object);\n"
        "}\n"
        "static void y1_direct_pin(void *reference) {\n"
        "    Y1DirectObject *object = reference;\n"
        "    ++object->pins;\n"
        "}\n"
        "static void y1_direct_unpin(Y1DirectContext *ctx, void *reference) {\n"
        "    Y1DirectObject *object = reference;\n"
        "    if (object && !--object->pins && !object->references) y1_free(ctx->runtime, object);\n"
        "}\n"
        "static void y1_direct_hold(Y1DirectContext *ctx, void *reference, bool adopt) {\n"
        "    if (!reference) return;\n"
        "    if (ctx->temporary_count == ctx->temporary_capacity) {\n"
        "        if (ctx->temporary_capacity > SIZE_MAX / (2 * sizeof(*ctx->temporaries)))\n"
        "            y1_direct_fail(ctx, \"<runtime>\", 0, 0, \"temporary reference capacity exceeded\");\n"
        "        size_t capacity = ctx->temporary_capacity ? 2 * ctx->temporary_capacity : 16;\n"
        "        Y1DirectObject **values = realloc(ctx->temporaries, capacity * sizeof(*values));\n"
        "        if (!values) y1_direct_fail(ctx, \"<runtime>\", 0, 0, \"allocation failed\");\n"
        "        ctx->temporaries = values;\n"
        "        ctx->temporary_capacity = capacity;\n"
        "    }\n"
        "    if (!adopt) y1_direct_retain(reference);\n"
        "    ctx->temporaries[ctx->temporary_count++] = reference;\n"
        "}\n"
        "static void y1_direct_rewind(Y1DirectContext *ctx, size_t mark) {\n"
        "    while (ctx->temporary_count > mark)\n"
        "        y1_direct_release(ctx, ctx->temporaries[--ctx->temporary_count]);\n"
        "}\n", g->out);
}

static void direct_string_runtime(Graph *g) {
    fputs(
        "static uint32_t y1_direct_string_length(Y1DirectStr value) {\n"
        "    uint32_t bytes = 0;\n"
        "    if (value) memcpy(&bytes, (const void *)((uintptr_t)value - sizeof(bytes)), sizeof(bytes));\n"
        "    return bytes / 2;\n"
        "}\n"
        "static bool y1_direct_string_equal(Y1DirectStr a, Y1DirectStr b) {\n"
        "    size_t length = y1_direct_string_length(a);\n"
        "    return a == b || (length == y1_direct_string_length(b) &&\n"
        "        (!length || !memcmp(a, b, length * sizeof(*a))));\n"
        "}\n"
        "static Y1DirectStr y1_direct_argument(Y1DirectContext *ctx, uint64_t index) {\n"
        "    if (index > (uint64_t)ctx->argc || !ctx->argv[index][0]) return NULL;\n"
        "    if (!ctx->arguments) {\n"
        "        ctx->arguments = y1_alloc(ctx->runtime, ((size_t)ctx->argc + 1) * sizeof(*ctx->arguments));\n"
        "        if (!ctx->arguments) y1_direct_fail(ctx, \"<arguments>\", 0, 0, y1_error(ctx->runtime));\n"
        "    }\n"
        "    if (ctx->arguments[index]) return ctx->arguments[index];\n"
        "    Y1String text = {ctx->argv[index], strlen(ctx->argv[index])};\n"
        "    uint32_t scalar;\n"
        "    size_t length = 0;\n"
        "    for (size_t at = 0; at < text.size;) {\n"
        "        if (y1_utf8_decode(ctx->runtime, text, &at, &scalar))\n"
        "            y1_direct_fail(ctx, \"<arguments>\", 0, 0, y1_error(ctx->runtime));\n"
        "        length += scalar > 0xffff ? 2 : 1;\n"
        "    }\n"
        "    if (length > INT32_MAX || length > (SIZE_MAX - sizeof(uint32_t)) / 2 - 1)\n"
        "        y1_direct_fail(ctx, \"<arguments>\", 0, 0, \"string exceeds UTF-16 length limit\");\n"
        "    uint32_t *buffer = y1_alloc(ctx->runtime, sizeof(*buffer) + (length + 1) * sizeof(uint16_t));\n"
        "    if (!buffer) y1_direct_fail(ctx, \"<arguments>\", 0, 0, y1_error(ctx->runtime));\n"
        "    *buffer = (uint32_t)(length * 2);\n"
        "    uint16_t *units = (uint16_t *)(buffer + 1);\n"
        "    size_t position = 0;\n"
        "    for (size_t at = 0; at < text.size;) {\n"
        "        if (y1_utf8_decode(ctx->runtime, text, &at, &scalar))\n"
        "            y1_direct_fail(ctx, \"<arguments>\", 0, 0, y1_error(ctx->runtime));\n"
        "        if (scalar > 0xffff) {\n"
        "            scalar -= 0x10000;\n"
        "            units[position++] = (uint16_t)(0xd800 + (scalar >> 10));\n"
        "            scalar = 0xdc00 + (scalar & 1023);\n"
        "        }\n"
        "        units[position++] = (uint16_t)scalar;\n"
        "    }\n"
        "    units[position] = 0;\n"
        "    return ctx->arguments[index] = units;\n"
        "}\n"
        "static Y1Status y1_direct_utf8(Y1Context *runtime, Y1DirectStr value, Y1String *text) {\n"
        "    size_t length = y1_direct_string_length(value);\n"
        "    if (length > SIZE_MAX / sizeof(uint32_t))\n"
        "        return y1_error_set(runtime, Y1_ERROR_MEMORY, \"allocation overflow\");\n"
        "    uint32_t local[128];\n"
        "    uint32_t *scalars = length <= 128 ? local : y1_alloc(runtime, length * sizeof(*scalars));\n"
        "    if (!scalars) return Y1_ERROR_MEMORY;\n"
        "    size_t count = 0;\n"
        "    for (size_t at = 0; at < length; ++at) {\n"
        "        uint32_t scalar = value[at];\n"
        "        if (scalar >= 0xd800 && scalar <= 0xdbff) {\n"
        "            scalar = 0x10000 + ((scalar - 0xd800) << 10) + (value[++at] - 0xdc00);\n"
        "        }\n"
        "        scalars[count++] = scalar;\n"
        "    }\n"
        "    Y1Status status = y1_utf8_encode(runtime, scalars, count, text);\n"
        "    if (scalars != local) y1_free(runtime, scalars);\n"
        "    return status;\n"
        "}\n"
        "static Y1Status y1_direct_out(Y1Context *runtime, Y1DirectStr value) {\n"
        "    Y1String text;\n"
        "    Y1Status status = y1_direct_utf8(runtime, value, &text);\n"
        "    if (status) return status;\n"
        "    status = y1_io_out(runtime, text);\n"
        "    y1_free(runtime, (void *)text.data);\n"
        "    return status;\n"
        "}\n"
        "static Y1Status y1_direct_assert(Y1Context *runtime, bool condition, Y1DirectStr value) {\n"
        "    if (condition) return Y1_OK;\n"
        "    Y1String text;\n"
        "    Y1Status status = y1_direct_utf8(runtime, value, &text);\n"
        "    if (status) return status;\n"
        "    status = y1_assert(runtime, false, text);\n"
        "    y1_free(runtime, (void *)text.data);\n"
        "    return status;\n"
        "}\n", g->out);
}

static void direct_module_header(Graph *g, YCModule *module, const char *program_header) {
    DirectC c = {.graph = g};
    open_output(g, module->h_file, false);
    print(g, "#ifndef %s__HEADER\n#define %s__HEADER\n#include ", module->symbol, module->symbol);
    text(g, include_name(g, module->h_file, program_header));
    print(g, "\n");
    for (size_t i = 0; i < module->exports.size; ++i) {
        YCExport *entry = module->exports.data[i];
        if (entry->kind == 0) direct_signature(&c, entry->definition);
        else {
            print(g, "%s ", entry->kind == 2 ? "typedef" : "extern");
            direct_c_type(g, entry->kind == 2 ? entry->definition : ((YBinding *)entry->definition)->type);
            print(g, " %s", entry->symbol);
        }
        print(g, ";\n");
        if (entry->kind == 1) print(g, "extern bool bound_%zu;\n", lookup(g, entry->definition));
    }
    print(g, "void %s__module_main(Y1DirectContext *);\n#endif\n", module->symbol);
    close_output(g);
}

static void direct_module(Graph *g, size_t unit, YVec imports) {
    YCModule *module = g->output->modules.data[unit];
    DirectC c = {.graph = g};
    open_output(g, module->c_file, true);
    print(g, "#include ");text(g, base_name(module->h_file));print(g, "\n");
    for (size_t i = 0; i < imports.size; ++i) {
        YCModule *dependency = g->output->modules.data[*(size_t *)imports.data[i]];
        print(g, "#include ");text(g, include_name(g, module->c_file, dependency->h_file));print(g, "\n");
    }
    direct_storage(&c, module->scope);
    for (size_t i = 0; i < g->size; ++i) {
        Object *object = &g->objects[i];
        if (object->kind == CF && object->unit == unit && direct_function(object->pointer)) {
            direct_signature(&c, object->pointer);print(g, ";\n");
        }
    }
    for (size_t i = 0; i < g->size; ++i) {
        Object *object = &g->objects[i];
        if (object->kind != CF || object->unit != unit || !direct_function(object->pointer)) continue;
        YFunction *function = object->pointer;
        c.function = function;
        direct_signature(&c, function);print(g, " {\n");
        direct_check(&c, function->body, "ctx->depth++ >= 256", "call stack exhausted");
        if (function->owner) {
            direct_c_type(g, function->owner);
            print(g, " self = receiver;\n");
        }
        for (size_t j = 0; j < function->params.size; ++j) {
            YParam *parameter = function->params.data[j];
            if (!direct_owns(parameter->type)) continue;
            print(g, "y1_direct_retain("); direct_parameter_name(&c, function, j);
            print(g, "%s);\n", parameter->type->kind == Y_FUNCTION ? ".receiver" : "");
        }
        direct_storage(&c, function->scope);
        direct_statement(&c, function->body);
        if (function->results.size) direct_check(&c, function->body, "true", "function fell through without a result");
        else { direct_cleanup(&c); print(g, "--ctx->depth;\n"); }
        print(g, "}\n");
    }
    c.function = NULL;
    print(g, "void %s__module_main(Y1DirectContext *ctx) {\n"
             "static bool initialized;\nif (initialized) return;\ninitialized = true;\n", module->symbol);
    direct_statement(&c, module->root);
    print(g, "}\n");
    finish_source(g, module->c_file);
}

static bool emit_direct_program(Graph *g) {
    if (g->output->resources.size) return false;
    /* Direct method definitions are private to their C translation unit. */
    for (size_t i = 0; i < g->size; ++i) {
        Object *object = &g->objects[i];
        if (object->kind != CN || object->unit == SIZE_MAX) continue;
        YNode *node = object->pointer;
        if (node->function && node->function->owner &&
            file_unit(g, node->function->loc.file) != object->unit)
            return false;
    }
    for (size_t m = 0; m < g->output->modules.size; ++m) {
        YCModule *module = g->output->modules.data[m];
        if (!direct_statements(module->root)) return false;
        for (size_t i = 0; i < module->exports.size; ++i) {
            YCExport *entry = module->exports.data[i];
            if (entry->kind == 2 && !direct_type(entry->definition)) return false;
        }
    }
    g->output->direct = true;
    const char *program_header = output_name(g->y, g->output->directory, "_program", ".h");
    open_output(g, program_header, false);
    print(g, "#ifndef Y1_DIRECT_PROGRAM_H\n#define Y1_DIRECT_PROGRAM_H\n"
             "#include \"y1_std.h\"\n#include <stdio.h>\n#include <stdlib.h>\n#include <string.h>\n");
    direct_runtime_header(g);
    direct_string_runtime(g);
    for (size_t i = 0; i < g->size; ++i)
        if (g->objects[i].kind == CT && direct_class(g->objects[i].pointer))
            print(g, "typedef struct Y1Class_%zu Y1Class_%zu;\n", i, i);
    bool *emitted = y_alloc(g->y, g->size * sizeof(*emitted));
    for (size_t i = 0; i < g->size; ++i)
        if (g->objects[i].kind == CT && direct_struct(g->objects[i].pointer))
            direct_struct_layout(g, g->objects[i].pointer, emitted);
    for (size_t i = 0; i < g->size; ++i)
        if (g->objects[i].kind == CT && direct_type(g->objects[i].pointer))
            direct_function_type(g, g->objects[i].pointer, emitted);
    for (size_t i = 0; i < g->size; ++i)
        if (g->objects[i].kind == CT && direct_class(g->objects[i].pointer))
            direct_class_layout(g, g->objects[i].pointer);
    print(g, "#endif\n");
    close_output(g);
    for (size_t i = 0; i < g->output->modules.size; ++i)
        direct_module_header(g, g->output->modules.data[i], program_header);
    emit_modules(g, direct_module);

    YCModule *module = g->output->modules.data[0];
    open_output(g, g->output->main_file, true);
    print(g, "#include ");
    text(g, include_name(g, g->output->main_file, module->h_file));
    print(g, "\n#ifdef _WIN32\n#include <windows.h>\n#include <shellapi.h>\n#include <fcntl.h>\n#include <io.h>\n#endif\n"
             "static int native_start(int argc, char **argv) {\n"
             "#ifdef _WIN32\n_setmode(_fileno(stdin), _O_BINARY);\n_setmode(_fileno(stdout), _O_BINARY);\n_setmode(_fileno(stderr), _O_BINARY);\n#endif\n"
             "Y1DirectContext ctx = { y1_context_create(NULL), argc - 1, argv, 0 };\n"
             "if (!ctx.runtime) return 1;\n");
    print(g, "%s__module_main(&ctx);\nfree(ctx.temporaries);\ny1_context_destroy(ctx.runtime);\nreturn 0;\n}\n", module->symbol);
    if (g->options->embedded_entry)
        fputs("int y1_g0x_entry(int argc,char **argv){return native_start(argc,argv);}\n", g->out);
    else for (const char *const *line = c_main_lines; *line; ++line) fputs(*line, g->out);
    finish_source(g, g->output->main_file);
    return true;
}
