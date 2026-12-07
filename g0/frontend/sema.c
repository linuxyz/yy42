#include "yy42.h"
#include "builtins.h"
#include <string.h>
#include <stdlib.h>
#include <limits.h>

static YType *primitive(Y *y, const char *name, YKind kind, int bits, bool sign) {
    YType *t = y_alloc(y, sizeof(*t));
    t->name = y_string(y, name, strlen(name));
    t->kind = kind;
    t->bits = bits;
    t->sign = sign;
    y_push(y, &y->types, t);
    YBinding *b = y_bind(y, y->prelude, t->name, (YLoc){0});
    b->is_type = true;
    b->type = t;
    b->initialized = true;
    return t;
}
void y_init(Y *y) {
    y->prelude = y_env(y, NULL, "<prelude>");
    y->current = y->globals = y->prelude;
    y->warnings = true;
    y1_srand(y_runtime(y), 1);
    y->next_collection = 128;
    y->step_limit = UINT64_MAX;
    y->native_checks = 511;
    primitive(y, "void", Y_VOID, 0, false);
    y->boolean_type = primitive(y, "bool", Y_BOOL, 1, false);
    primitive(y, "char", Y_CHAR, 32, false);
    primitive(y, "str", Y_STR, 0, false);
    primitive(y, "class", Y_RESOURCE, 0, false);
    primitive(y, "nil", Y_NIL, 0, false);
    for (int b = 8; b <= 256; b *= 2) {
        char n[32];
        snprintf(n, sizeof(n), "i%d", b);
        primitive(y, n, Y_INT, b, true);
        snprintf(n, sizeof(n), "u%d", b);
        primitive(y, n, Y_INT, b, false);
    }
    primitive(y, "f32", Y_FLOAT, 32, true);
    primitive(y, "f64", Y_FLOAT, 64, true);
    y_register_builtins(y);
}
static bool region(YType *t) {
    return t && t->kind == Y_ARRAY && t->shape[0] == -1;
}
static bool composite(YType *t) {
    return t->kind == Y_ARRAY || t->kind == Y_STRUCT || t->kind == Y_STR;
}
static bool numeric(YType *t) {
    return t->kind == Y_INT || t->kind == Y_FLOAT;
}
static bool source_y0(Y*y){const char*file=y->current->file;size_t n=file?strlen(file):0;return n>=3&&!strcmp(file+n-3,".y0");}
static bool public_type(YType*t,int depth) {
    if(!t)return true;if(depth>128)return false;
    if(t->kind==Y_ARRAY)return public_type(t->element,depth+1);
    if(t->kind==Y_FUNCTION){for(size_t i=0;i<t->params.size;++i)if(!public_type(t->params.data[i],depth+1))return false;for(size_t i=0;i<t->results.size;++i)if(!public_type(t->results.data[i],depth+1))return false;return true;}
    if(t->kind!=Y_CLASS&&t->kind!=Y_STRUCT)return true;
    bool named=false;
    for(YEnv*e=t->scope?t->scope->parent:NULL;e;e=e->parent)for(size_t i=0;i<e->bindings.size;++i){YBinding*b=e->bindings.data[i];if(b->is_type&&b->type==t){named=true;if(b->name[0]!='_'&&(!e->owner||public_type(e->owner,depth+1)))return true;}}
    return !named;
}
bool y_function_exported(YFunction*f) {
    if(!f->name||f->name[0]=='_'||!public_type(f->owner,0))return false;
    for(size_t i=0;i<f->params.size;++i)if(!public_type(((YParam*)f->params.data[i])->type,0))return false;
    for(size_t i=0;i<f->results.size;++i)if(!public_type(f->results.data[i],0))return false;return true;
}
static bool visible_function(Y*y,YFunction*f) {
    return (f->loc.file&&y->current->file&&!strcmp(f->loc.file,y->current->file))||y_function_exported(f);
}
static YBinding *argument_root(YNode *node) {
    if(!node)return NULL;
    if (node->kind == YN_NAME)
        return node->binding;
    if (node->kind == YN_MEMBER || node->kind == YN_INDEX)
        return argument_root(node->a);
    return NULL;
}
static void call_warnings(Y *y, YFunction *function, YNode *call) {
    if (y->active && function->mutates_shape)
        y->active->mutates_shape = true;
    if (!y->warnings)
        return;
    for (size_t i = 0; i < function->params.size; ++i) {
        YParam *param = function->params.data[i];
        YNode *arg = i<call->body.size?call->body.data[i]:param->initial;
        if(!arg)continue;
        if (arg->copy_arg && param->readonly)
            fprintf(stderr, "%s:%d:%d: warning: copy argument for const parameter\n",
                    arg->token.loc.file, arg->token.loc.line, arg->token.loc.column);
        if (!function->mutates_shape || !composite(arg->type))
            continue;
        YBinding *root = argument_root(arg);
        for (size_t j = i + 1; root && j < function->params.size; ++j)
            if (root == argument_root(j<call->body.size?call->body.data[j]:((YParam*)function->params.data[j])->initial)) {
                fprintf(stderr,
                        "%s:%d:%d: warning: aliased composite arguments may be invalidated by "
                        "array length changes\n",
                        call->token.loc.file, call->token.loc.line, call->token.loc.column);
                return;
            }
    }
}
static YType *common(Y *y, YType *a, YType *b, YLoc loc) {
    if (a == b) {
        if (a->kind == Y_NIL)
            y_fail(y, loc, "nil requires a concrete branch type");
        return a;
    }
    if (a->kind == Y_NIL && y_match(a, b) >= 0)
        return b;
    if (b->kind == Y_NIL && y_match(b, a) >= 0)
        return a;
    YType *best = NULL;
    int best_score = INT_MAX;
    for (size_t i = 0; i < y->types.size; ++i) {
        YType *t = y->types.data[i];
        if (!numeric(t))
            continue;
        int x = y_match(a, t), z = y_match(b, t);
        if (x >= 0 && z >= 0 && x + z < best_score) {
            best = t;
            best_score = x + z;
        }
    }
    if (!best)
        y_fail(y, loc, "no common type");
    return best;
}
static bool constant(YNode *n) {
    if (!n)
        return false;
    if (n->kind == YN_LITERAL || n->kind == YN_SIZEOF)
        return true;
    if (n->kind == YN_NAME) {
        YBinding *b = n->binding;
        return b && b->readonly && b->value.type;
    }
    if (n->kind == YN_UNARY)
        return strcmp(n->op, "*") && constant(n->a);
    if (n->kind == YN_BINARY)
        return constant(n->a) && constant(n->b);
    if (n->kind == YN_CONDITIONAL)
        return constant(n->a) && constant(n->b) && constant(n->c);
    if (n->kind == YN_CALL && n->op && !strcmp(n->op, "cast"))
        return n->body.size == 1 && constant(n->body.data[0]);
    return false;
}
static YInt const_int(Y *y, YNode *n) {
    if (!constant(n))
        y_fail(y, n->token.loc, "expected compile-time constant");
    if (n->kind == YN_LITERAL) {
        if (n->token.kind == YT_CHARACTER) {
            size_t at = 0;
            return y_int(n->token.text.size ? y_decode(y, n->token.text, &at, n->token.loc)
                                            : 0x110000);
        }
        if (!strcmp(n->token.text.data, "true"))
            return y_int(1);
        if (!strcmp(n->token.text.data, "false"))
            return y_int(0);
        return y_number(y, n->token).integer;
    }
    if (n->kind == YN_NAME)
        return ((YBinding *)n->binding)->value.integer;
    if (n->kind == YN_SIZEOF) {
        size_t size, align;
        y_layout(y, n->syntax, &size, &align, n->token.loc);
        YInt v = {0};
        v.words[0] = (uint32_t)size;
        v.words[1] = (uint32_t)((uint64_t)size >> 32);
        return v;
    }
    if (n->kind == YN_UNARY) {
        YInt a = const_int(y, n->a);
        if (!strcmp(n->op, "-"))
            return y_int_op(y, "-", y_int(0), a, n->token.loc);
        if (!strcmp(n->op, "~"))
            return y_int_op(y, "-", y_int_op(y, "-", y_int(0), a, n->token.loc), y_int(1),
                            n->token.loc);
        if (!strcmp(n->op, "!"))
            return y_int(y_int_zero(a));
        return a;
    }
    if (n->kind == YN_CALL)
        return const_int(y, n->body.data[0]);
    if (n->kind == YN_CONDITIONAL)
        return const_int(y, y_int_zero(const_int(y, n->a)) ? n->c : n->b);
    YInt a = const_int(y, n->a);
    if (!strcmp(n->op, "&&") && y_int_zero(a))
        return y_int(0);
    if (!strcmp(n->op, "||") && !y_int_zero(a))
        return y_int(1);
    YInt b = const_int(y, n->b);
    int c = y_int_compare(a, b);
    if (!strcmp(n->op, "=="))
        return y_int(c == 0);
    if (!strcmp(n->op, "!="))
        return y_int(c != 0);
    if (!strcmp(n->op, "<"))
        return y_int(c < 0);
    if (!strcmp(n->op, ">"))
        return y_int(c > 0);
    if (!strcmp(n->op, "<="))
        return y_int(c <= 0);
    if (!strcmp(n->op, ">="))
        return y_int(c >= 0);
    return y_int_op(y, n->op, a, b, n->token.loc);
}
static YType *resolve(Y *y, YType *s, YLoc loc) {
    if (!s)
        y_fail(y, loc, "missing type");
    if (s->kind == Y_FUNCTION) {
        YVec p = {0}, r = {0};
        for (size_t i = 0; i < s->params.size; ++i)
            y_push(y, &p, resolve(y, s->params.data[i], loc));
        for (size_t i = 0; i < s->results.size; ++i) {
            YType *t = resolve(y, s->results.data[i], loc);
            if (region(t))
                y_fail(y, loc, "view return type");
            y_push(y, &r, t);
        }
        return y_function_type(y, p, r, s->readonly);
    }
    if (s->kind == Y_ARRAY) {
        YType *e = resolve(y, s->element, loc);
        if (region(e))
            y_fail(y, loc, "view cannot be an array element");
        int64_t *shape = s->shape;
        if (!shape) {
            shape = y_alloc(y, s->rank * sizeof(*shape));
            for (size_t i = 0; i < s->rank; ++i) {
                YNode *dim = s->dimensions.data[i];
                y_infer(y, dim, NULL);
                YInt n = const_int(y, dim);
                if (n.negative || y_int_zero(n) || !y_int_fits(n, 32, true))
                    y_fail(y, loc, "array length must be positive i32 constant");
                shape[i] = n.words[0];
            }
        }
        return y_array_type(y, e, shape, s->rank);
    }
    const char *part = s->name;
    const char *dot = strchr(part, '.');
    YBinding *b = y_find(y->current, dot ? y_string(y, part, (size_t)(dot-part)) : part);
    while (dot && b) {
        YEnv *scope = b->is_type ? b->type->scope : b->value.module;
        if (!scope) y_fail(y, loc, "qualified type requires module or type");
        part = dot + 1;
        dot = strchr(part, '.');
        const char *name = dot ? y_string(y, part, (size_t)(dot-part)) : part;
        if (name[0] == '_' && scope->file && y->current->file &&
            strcmp(scope->file, y->current->file))
            y_fail(y, loc, "private type: %s", name);
        b = NULL;
        for (size_t i = 0; i < scope->bindings.size; ++i) {
            YBinding *member = scope->bindings.data[i];
            if (!strcmp(member->name, name)) { b = member; break; }
        }
    }
    if (!b || !b->is_type)
        y_fail(y, loc, "unknown name: %s", s->name);
    return b->type;
}
static void require(Y *y, YNode *n, YType *t, bool copy) {
    YType *a = y_infer(y, n, t);
    if (y_match(a, t) >= 0)
        return;
    if (copy && region(a) && t->kind == Y_ARRAY && a->element == t->element && a->rank == t->rank)
        return;
    y_fail(y, n->token.loc, "cannot use %s as %s", a->name, t->name);
}
/* Field matching is local syntax sugar, never a general type conversion. */
static bool member_visible(Y *y, YType *owner, const char *name) {
    return name[0] != '_' ||
           (owner->scope && owner->scope->file && y->current->file &&
            !strcmp(owner->scope->file, y->current->file));
}
static int direct_field(Y *y, YNode *source, YType *target, bool writable) {
    YType *owner = source->type;
    if (owner->kind != Y_STRUCT && owner->kind != Y_CLASS)
        return 0;
    for (size_t i = 0; i < owner->fields.size; ++i) {
        YParam *field = owner->fields.data[i];
        if (member_visible(y, owner, field->name) && y_match(field->type, target) >= 0 &&
            (!writable || (!field->readonly && !source->readonly_path)))
            return (int)i + 1;
    }
    return 0;
}
static int argument_match(Y *y, YNode *arg, YType *target, bool readonly,
                          bool allow_fields, int *selected) {
    YType *actual = y_infer(y, arg, target);
    *selected = 0;
    if (arg->copy_arg && !composite(target))
        return -1;
    bool writable = composite(target) && !readonly;
    int match = y_match(actual, target);
    if (match >= 0)
        return writable && arg->readonly_path ? -1 : match;
    if (allow_fields)
        *selected = direct_field(y, arg, target, writable);
    return *selected ? 10000 : -1;
}
static YBinding *member_binding(Y *y, YNode *n) {
    YType *t = y_infer(y, n->a, NULL);
    if (t->kind != Y_MODULE)
        return NULL;
    YBinding *owner = n->a->binding;
    YEnv *module = owner ? owner->value.module : n->a->module;
    YBinding *b = NULL;for(size_t i=0;i<module->bindings.size;++i){YBinding*candidate=module->bindings.data[i];if(!strcmp(candidate->name,n->name)){b=candidate;break;}}
    if (!b || n->name[0] == '_')
        y_fail(y, n->token.loc, "unknown exported name: %s", n->name);
    if(b->type&&b->type->kind==Y_MODULE)y_fail(y,n->token.loc,"import binding is not exported: %s",n->name);
    return b;
}
YType *y_infer(Y *y, YNode *n, YType *expected) {
    YLoc loc = n->token.loc;
    n->location = n->writable = n->readonly_path = false;
    YType *t = NULL;
    switch (n->kind) {
    case YN_LITERAL:
        if (n->token.kind == YT_STRING)
            t = y_type(y, "str");
        else if (n->token.kind == YT_CHARACTER) {
            t = y_type(y, "char");
            n->literal_value=y_alloc(y,sizeof(*n->literal_value));n->literal_value->type=t;
            size_t offset=0;n->literal_value->character=n->token.text.size?y_decode(y,n->token.text,&offset,loc):0x110000;
        }
        else if (!strcmp(n->token.text.data, "true") || !strcmp(n->token.text.data, "false"))
            t = y_type(y, "bool");
        else if (!strcmp(n->token.text.data, "nil"))
            t = y_type(y, "nil");
        else {
            n->literal_value=y_alloc(y,sizeof(*n->literal_value));
            *n->literal_value=y_number(y,n->token);t=n->literal_value->type;
        }
        break;
    case YN_NAME: {
        if (!strcmp(n->name, "this")) {
            if (!y->active || !y->active->owner)
                y_fail(y, loc, "this outside method");
            t = y->active->owner;
            n->location = n->writable = true;
            break;
        }
        if (n->name[0] == '$') {
            t = y_type(y, !strcmp(n->name, "$#") ? "i32" : "str");
            if (y->active && n->name[1] >= '1' && n->name[1] <= '9') {
                size_t i = (size_t)strtoul(n->name + 1, NULL, 10);
                if (i > y->active->params.size)
                    y_fail(y, loc, "parameter index exceeds arity");
                t = ((YParam *)y->active->params.data[i - 1])->type;
            }
            break;
        }
        YBinding *b = y_find(y->current, n->name);
        if (!b)
            y_fail(y, loc, "unknown name: %s", n->name);
        n->binding = b;
        if (b->functions.size) {
            for (size_t i = 0; i < b->functions.size; ++i) {
                YFunction *f = b->functions.data[i];
                if(!visible_function(y,f))continue;
                if (!expected || y_match(f->type, expected) >= 0) {
                    if (expected && f->returns_position)
                        y_fail(y, loc, "position-return function has no ordinary function-value type");
                    n->function = f;
                    t = f->type;
                    break;
                }
            }
            if (!t)
                y_fail(y, loc, "function signature mismatch");
        } else {
            t = b->type;
            n->location = !b->is_type && t->kind != Y_MODULE;
            n->writable = n->location && !b->readonly;
            n->readonly_path = b->readonly;
        }
        break;
    }
    case YN_ARRAY: {
        YType *element = NULL, *concrete = expected;
        if (expected && expected->kind == Y_ARRAY) {
            if (region(expected)) {
                if (expected->rank == 1) {
                    int64_t size = n->body.size ? (int64_t)n->body.size : -2;
                    concrete = y_array_type(y, expected->element, &size, 1);
                } else {
                    int64_t *shape = y_alloc(y, expected->rank * sizeof(*shape));
                    YNode *row = n;
                    for (size_t i = 0; i < expected->rank; ++i) {
                        if (row->kind != YN_ARRAY || !row->body.size)
                            y_fail(y, loc, "rectangle requires positive dimensions");
                        shape[i] = (int64_t)row->body.size;
                        row = row->body.data[0];
                    }
                    concrete = y_array_type(y, expected->element, shape, expected->rank);
                }
            }
            if (concrete->shape[0] >= 0 && (size_t)concrete->shape[0] != n->body.size)
                y_fail(y, loc, "array literal shape mismatch");
            element = concrete->rank == 1 ? concrete->element
                                          : y_array_type(y, concrete->element, concrete->shape + 1,
                                                         concrete->rank - 1);
        } else if (n->body.size)
            element = y_infer(y, n->body.data[0], NULL);
        else
            y_fail(y, loc, "empty array needs context");
        for (size_t i = 0; i < n->body.size; ++i)
            if (y_infer(y, n->body.data[i], element) != element)
                y_fail(y, loc, "array element type mismatch");
        if (concrete && concrete->kind == Y_ARRAY)
            t = concrete;
        else {
            int64_t size = (int64_t)n->body.size;
            t = y_array_type(y, element, &size, 1);
        }
        break;
    }
    case YN_MEMBER: {
        YBinding *b = member_binding(y, n);
        if (b) {
            n->binding = b;
            if (b->functions.size) {
                for (size_t i = 0; i < b->functions.size; ++i) {
                    YFunction *f = b->functions.data[i];
                if(!visible_function(y,f))continue;
                    if (!expected || y_match(f->type, expected) >= 0) {
                        n->function = f;
                        t = f->type;
                        break;
                    }
                }
            } else {
                t = b->type;
                n->location = !b->is_type;
                n->writable = !b->readonly;
                n->readonly_path = b->readonly;
            }
            if (!t)
                y_fail(y, loc, "function signature mismatch");
            break;
        }
        YType *owner = y_infer(y, n->a, NULL);
        if (n->a->kind == YN_INDEX && n->a->op && !strcmp(n->name, "len")) {
            t = y_type(y, "i32");
            break;
        }
        if (!strcmp(n->name, "len") && (owner->kind == Y_ARRAY || owner->kind == Y_STR)) {
            t = y_type(y, owner->kind == Y_ARRAY && owner->rank > 1 ? "u64" : "i32");
            break;
        }
        for (size_t i = 0; i < owner->fields.size; ++i) {
            YParam *f = owner->fields.data[i];
            if (!strcmp(f->name, n->name) && member_visible(y, owner, f->name)) {
                n->field = (int)i;
                t = f->type;
                n->location = n->a->location || owner->kind == Y_CLASS;
                n->readonly_path = n->a->readonly_path || f->readonly;
                n->writable = n->a->writable && !f->readonly;
                break;
            }
        }
        if (!t)
            for (size_t i = 0; i < owner->methods.size; ++i) {
                YFunction *f = owner->methods.data[i];
                if(!visible_function(y,f))continue;
                if (!strcmp(f->name, n->name) && member_visible(y, owner, f->name) &&
                    (!expected || y_match(f->type, expected) >= 0)) {
                    if (expected && f->returns_position)
                        y_fail(y, loc, "position-return function has no ordinary function-value type");
                    n->function = f;
                    t = f->type;
                    break;
                }
            }
        if (!t)
            y_fail(y, loc, "unknown field or method: %s", n->name);
        break;
    }
    case YN_INDEX: {
        YType *a = y_infer(y, n->a, NULL);
        if (a->kind != Y_ARRAY)
            y_fail(y, loc, "index requires array");
        if (n->op) {
            t = y_type(y, "i32");
            break;
        }
        if (n->body.size > a->rank)
            y_fail(y, loc, "too many indices");
        for (size_t i = 0; i < n->body.size; ++i)
            require(y, n->body.data[i], y_type(y, "i32"), false);
        t = n->body.size == a->rank
                ? a->element
                : y_array_type(y, a->element, a->shape + n->body.size, a->rank - n->body.size);
        n->location = n->a->location;
        n->writable = n->a->writable;
        n->readonly_path = n->a->readonly_path;
        break;
    }
    case YN_UNARY:
        t = y_infer(y, n->a, expected);
        if (!strcmp(n->op, "*")) {
            if (!n->copy_arg)
                y_fail(y, loc, "copy marker only in call argument");
            if (!composite(t))
                y_fail(y, loc, "copy requires composite");
        } else if (!strcmp(n->op, "!")) {
            if (t->kind != Y_BOOL)
                y_fail(y, loc, "logical not requires bool");
        } else if (!strcmp(n->op, "~")) {
            if (t->kind != Y_INT)
                y_fail(y, loc, "bitwise not requires integer");
        } else if (!numeric(t))
            y_fail(y, loc, "numeric operand required");
        break;
    case YN_BINARY: {
        YType *a = y_infer(y, n->a, NULL), *b = y_infer(y, n->b, n->b->kind == YN_ARRAY ? a : NULL);
        if (!strcmp(n->op, "&&") || !strcmp(n->op, "||")) {
            if (a->kind != Y_BOOL || b->kind != Y_BOOL)
                y_fail(y, loc, "logical operands require bool");
            t = y_type(y, "bool");
        } else if (!strcmp(n->op, "==") || !strcmp(n->op, "!=")) {
            if (y_match(a, b) < 0 && y_match(b, a) < 0)
                common(y, a, b, loc);
            t = y_type(y, "bool");
        } else if (strchr("<>", n->op[0]) && strcmp(n->op, "<<") && strcmp(n->op, ">>")) {
            YType *ordered = common(y, a, b, loc);
            if (!numeric(ordered) && ordered->kind != Y_CHAR && ordered->kind != Y_STR)
                y_fail(y, loc, "ordered comparison requires numeric, char or str operands");
            t = y_type(y, "bool");
        } else if (!strcmp(n->op, "+") && a->kind == Y_STR && b == a)
            t = a;
        else {
            bool arithmetic = !strcmp(n->op, "+") || !strcmp(n->op, "-") ||
                              !strcmp(n->op, "*") || !strcmp(n->op, "/") || !strcmp(n->op, "%");
            n->rhs_field = 0;
            if (arithmetic && numeric(a) && (b->kind == Y_STRUCT || b->kind == Y_CLASS)) {
                n->rhs_field = direct_field(y, n->b, a, false);
                if (!n->rhs_field)
                    y_fail(y, loc, "no matching direct field for arithmetic right operand");
                t = a;
            } else
                t = common(y, a, b, loc);
            if (!numeric(t))
                y_fail(y, loc, "numeric operands required");
            if ((!strcmp(n->op, "%") || !strcmp(n->op, "<<") || !strcmp(n->op, ">>") ||
                 !strcmp(n->op, "&") || !strcmp(n->op, "|") || !strcmp(n->op, "^")) && t->kind != Y_INT)
                y_fail(y, loc, "operator requires integer operands");
        }
        break;
    }
    case YN_CONDITIONAL:
        require(y, n->a, y_type(y, "bool"), false);
        t = common(y, y_infer(y, n->b, expected), y_infer(y, n->c, expected), loc);
        break;
    case YN_RECORD:
    case YN_NEW: {
        if (n->kind == YN_NEW)
            t = n->syntax ? resolve(y, n->syntax, loc) : expected;
        else
            t = y_infer(y, n->a, NULL);
        if (!t || t->kind != (n->kind == YN_NEW ? Y_CLASS : Y_STRUCT))
            y_fail(y, loc, "invalid record construction");
        for (size_t i = 0; i < n->labels.size; ++i) {
            YParam *field = NULL;
            for (size_t j = 0; j < t->fields.size; ++j)
                if (!strcmp(((YParam *)t->fields.data[j])->name, n->labels.data[i]))
                    field = t->fields.data[j];
            if (!field)
                y_fail(y, loc, "unknown initializer field");
            for (size_t j = 0; j < i; ++j)
                if (!strcmp(n->labels.data[j], n->labels.data[i]))
                    y_fail(y, loc, "duplicate initializer field");
            require(y, n->body.data[i], field->type, true);
        }
        break;
    }
    case YN_SIZEOF:
        if (source_y0(y))
            y_fail(y, loc, "sizeof is Y1-only");
        n->syntax = resolve(y, n->syntax, loc);
        size_t size, align;
        y_layout(y, n->syntax, &size, &align, loc);
        t = y_type(y, "u64");
        break;
    case YN_CALL: {
        if (n->a && n->a->kind == YN_NAME && !strcmp(n->a->name, "cstr")) {
            if (n->body.size != 1)
                y_fail(y, loc, "cstr requires str");
            YNode *arg = n->body.data[0];
            require(y, arg, y_type(y, "str"), false);
            if (arg->token.kind == YT_STRING &&
                memchr(arg->token.text.data, 0, arg->token.text.size))
                y_fail(y, loc, "C string contains NUL");
            n->op = "cstr";
            t = y_type(y, "class");
            break;
        }
        if (n->op && !strcmp(n->op, "statement")) {
            t = y_infer(y, n->a, NULL);
            break;
        }
        if (n->syntax ||
            (n->a && n->a->kind == YN_NAME && y_find(y->current, n->a->name) &&
             y_find(y->current, n->a->name)->is_type) ||
            (n->a && n->a->kind == YN_MEMBER && member_binding(y, n->a) &&
             member_binding(y, n->a)->is_type)) {
            t = n->syntax                 ? resolve(y, n->syntax, loc)
                : n->a->kind == YN_MEMBER ? member_binding(y, n->a)->type
                                          : y_find(y->current, n->a->name)->type;
            if (t->kind == Y_RESOURCE && n->body.size == 2) {
                YNode *raw = n->body.data[0];
                YType *a = y_infer(y, raw, NULL), *release = y_infer(y, n->body.data[1], NULL);
                if (a->kind != Y_RESOURCE && a->kind != Y_NIL)
                    y_fail(y, loc, "resource requires anonymous class");
                if (release->kind != Y_FUNCTION || release->params.size != 1 ||
                    ((YType *)release->params.data[0])->kind != Y_RESOURCE)
                    y_fail(y, loc, "release function requires one class parameter");
                YNode *initial = raw->binding ? ((YBinding *)raw->binding)->initial : raw;
                if (initial && initial->op &&
                    (!strcmp(initial->op, "resource") || !strcmp(initial->op, "cstr")))
                    y_fail(y, loc, "resource already has release action");
                n->op = "resource";
                break;
            }
            if (n->body.size != 1)
                y_fail(y, loc, "conversion requires one argument");
            YType *a = y_infer(y, n->body.data[0], NULL);
            if (!(numeric(t) && numeric(a) || a == t || a->kind == Y_BOOL && t->kind == Y_INT ||
                  a->kind == Y_CHAR && (t->kind == Y_STR || t->kind == Y_INT) ||
                  a->kind == Y_INT && t->kind == Y_CHAR || a->kind == Y_STR && t->kind == Y_ARRAY ||
                  a->kind == Y_ARRAY && t->kind == Y_STR ||
                  a->kind == Y_RESOURCE && t->kind == Y_STR ||
                  a->kind == Y_STR && t->kind == Y_RESOURCE))
                y_fail(y, loc, "unsupported conversion");
            n->op = "cast";
            if (t->kind == Y_INT && a->kind == Y_INT && constant(n->body.data[0]) &&
                !y_int_fits(const_int(y, n->body.data[0]), t->bits, t->sign))
                y_fail(y, loc, "constant conversion overflow");
            break;
        }
        for (size_t i = 0; i < n->body.size; ++i) {
            YNode *arg = n->body.data[i];
            if (arg->kind == YN_UNARY && !strcmp(arg->op, "*"))
                arg->copy_arg = true;
        }
        if (n->a && n->a->kind == YN_MEMBER &&
            (!strcmp(n->a->name, "append") || !strcmp(n->a->name, "pop"))) {
            YType *a = y_infer(y, n->a->a, NULL);
            if (a->kind == Y_ARRAY) {
                if (y->active)
                    y->active->mutates_shape = true;
                if (a->shape[0] != -2 || !n->a->a->writable)
                    y_fail(y, loc, "length change requires writable dynamic array");
                if (!strcmp(n->a->name, "append")) {
                    if (n->body.size != 1)
                        y_fail(y, loc, "append requires one argument");
                    require(y, n->body.data[0], a->element, false);
                    t = y_type(y, "void");
                } else {
                    if (n->body.size)
                        y_fail(y, loc, "pop takes no arguments");
                    t = a->element;
                }
                n->op = n->a->name;
                break;
            }
        }
        YBinding *b = NULL;
        if (n->a->kind == YN_NAME)
            b = y_find(y->current, n->a->name);
        else if (n->a->kind == YN_MEMBER)
            b = member_binding(y, n->a);
        YFunction *best = NULL;
        int score = INT_MAX;
        if (b && b->functions.size) {
            for (size_t k = 0; k < b->functions.size; ++k) {
                YFunction *f = b->functions.data[k];
                if(!visible_function(y,f))continue;
                size_t required = f->params.size;
                while (required && ((YParam *)f->params.data[required - 1])->initial)
                    --required;
                if (n->body.size < required || n->body.size > f->params.size)
                    continue;
                int sum = 0;
                bool ok = true;
                for (size_t i = 0; i < n->body.size; ++i) {
                    YParam *p = f->params.data[i];
                    YNode *arg = n->body.data[i];
                    int selected;
                    int match = argument_match(y, arg, p->type, p->readonly, !f->external,
                                               &selected);
                    if (match < 0) {
                        ok = false;
                        break;
                    }
                    sum += match;
                }
                if (ok && (sum < score || (sum == score && expected && f->results.size == 1 &&
                                           f->results.data[0] == expected))) {
                    best = f;
                    score = sum;
                }
            }
            if (!best)
                y_fail(y, loc, "no matching overload");
            n->function = best;
            n->argument_fields = y_alloc(y, n->body.size * sizeof(int));
            for (size_t i = 0; i < n->body.size; ++i) {
                YParam *p = best->params.data[i];
                if (argument_match(y, n->body.data[i], p->type, p->readonly, !best->external,
                                   &n->argument_fields[i]) < 0)
                    y_fail(y, loc, "no matching argument");
            }
            call_warnings(y, best, n);
            t = best->results.size == 1 ? best->results.data[0] : y_type(y, "void");
        } else {
            YType *f = y_infer(y, n->a, NULL);
            if (f->kind != Y_FUNCTION || f->params.size != n->body.size)
                y_fail(y, loc, "function call signature mismatch");
            n->function = n->a->kind == YN_NAME || n->a->kind == YN_MEMBER ? n->a->function : NULL;
            n->argument_fields = y_alloc(y, n->body.size * sizeof(int));
            for (size_t i = 0; i < n->body.size; ++i) {
                if (argument_match(y, n->body.data[i], f->params.data[i], f->readonly[i],
                                   !n->function || !n->function->external,
                                   &n->argument_fields[i]) < 0)
                    y_fail(y, loc, "no matching argument or writable argument required");
            }
            t = f->results.size == 1 ? f->results.data[0] : y_type(y, "void");
        }
        if (n->function && n->function->returns_position) {
            n->location = true;
            n->readonly_path = n->function->result_readonly ||
                (n->a->kind == YN_MEMBER && n->function->owner && n->a->a->readonly_path);
            n->writable = !n->readonly_path;
        } else if (t->kind == Y_CLASS || t->kind == Y_RESOURCE)
            n->location = n->writable = true;
        break;
    }
    default:
        y_fail(y, loc, "expected expression");
    }
    n->type = t;
    return t;
}
static void check_stmt(Y *, YNode *);
static bool falls(YNode *n) {
    if (!n)
        return true;
    if (n->kind == YN_RETURN || n->kind == YN_BREAK || n->kind == YN_CONTINUE)
        return false;
    if (n->kind == YN_BLOCK) {
        for (size_t i = 0; i < n->body.size; ++i)
            if (!falls(n->body.data[i]))
                return false;
        return true;
    }
    if (n->kind == YN_IF)
        return !n->second || falls(n->first) || falls(n->second);
    if (n->kind == YN_SWITCH) {
        for (size_t i = 0; i < n->arms.size; ++i)
            if (falls(n->arms.data[i]))
                return true;
        return false;
    }
    if ((n->kind == YN_WHILE || n->kind == YN_FOR) &&
        (!n->a || n->a->kind == YN_LITERAL && !strcmp(n->a->token.text.data, "true")))
        return false;
    return true;
}
static void check_function(Y *y, YFunction *f) {
    YEnv *saved = y->current;
    YFunction *active = y->active;
    int loops = y->loops;
    f->scope = y_env(y, saved, saved->file);
    f->scope->owner = f->owner;
    y->current = f->scope;
    y->active = f;
    y->loops = 0;
    for (size_t i = 0; i < f->params.size; ++i) {
        YParam *p = f->params.data[i];
        if (!strcmp(p->name, "_"))
            continue;
        YBinding *b = y_bind(y, y->current, p->name, p->loc);
        b->type = p->type;
        b->readonly = p->readonly;
        b->initialized = true;
    }
    check_stmt(y, f->body);
    if (f->results.size && falls(f->body))
        y_fail(y, f->loc, "value-returning function may fall through");
    y->current = saved;
    y->active = active;
    y->loops = loops;
}
static bool default_without_calls(YNode*n) {
    if(!n)return true;
    if(n->kind==YN_NEW||n->kind==YN_RECORD)return false;
    if(n->kind==YN_CALL&&(!n->op||strcmp(n->op,"cast")))return false;
    YNode*children[]={n->a,n->b,n->c};for(size_t i=0;i<sizeof(children)/sizeof(*children);++i)if(!default_without_calls(children[i]))return false;
    for(size_t i=0;i<n->body.size;++i)if(!default_without_calls(n->body.data[i]))return false;return true;
}
static void each_target(Y *y, YNode *decl, YType *item) {
    if (decl->kind == YN_VARIABLE) {
        check_stmt(y, decl);
        if (y_match(item, decl->type) < 0) y_fail(y, decl->token.loc, "foreach element type mismatch");
    } else {
        YNode *target = decl->a;
        if (target && target->kind == YN_NAME && !strcmp(target->name, "_")) return;
        YType *type = y_infer(y, target, NULL);
        if (!target->location || !target->writable || y_match(item, type) < 0)
            y_fail(y, decl->token.loc, "foreach requires compatible writable variable");
    }
}
static bool owned_local(Y *y, YNode *n) {
    if (n->kind == YN_CALL && (!n->function || !n->function->returns_position)) return true;
    if (n->kind == YN_NAME) {
        YBinding *b = n->binding;
        if (!b || b->scope != y->active->scope) return false;
        for (size_t i = 0; i < y->active->params.size; ++i) {
            YParam *p = y->active->params.data[i];
            if (!strcmp(p->name, n->name) && composite(p->type)) return false;
        }
        return true;
    }
    if (n->kind == YN_MEMBER || n->kind == YN_INDEX) {
        if (n->a->type->kind == Y_CLASS) return false;
        return owned_local(y, n->a);
    }
    return false;
}
static void check_stmt(Y *y, YNode *n) {
    if (!n)
        return;
    YLoc loc = n->token.loc;
    switch (n->kind) {
    case YN_BLOCK:
        for (size_t i = 0; i < n->body.size; ++i)
            check_stmt(y, n->body.data[i]);
        break;
    case YN_VARIABLE: {
        YType *t = resolve(y, n->syntax, loc);
        if (region(t))
            y_fail(y, loc, "view storage forbidden");
        YBinding *b = y_bind(y, y->current, n->name, loc);
        b->type = t;
        b->initial = n->a;
        b->readonly = n->readonly;
        b->initialized = true;
        n->binding = b;
        n->type = t;
        if (n->a) {
            require(y, n->a, t, true);
            if (n->readonly && constant(n->a) &&
                (t->kind == Y_INT || t->kind == Y_BOOL || t->kind == Y_CHAR)) {
                b->value.type = t;
                b->value.integer = const_int(y, n->a);
            }
        }
        break;
    }
    case YN_ALIAS: {
        YBinding *b = y_bind(y, y->current, n->name, loc);
        b->is_type = true;
        b->type = resolve(y, n->syntax, loc);
        n->type = b->type;
        break;
    }
    case YN_FUNCTION: {
        YFunction *f = n->function;
        y_push(y, &y->functions, f);
        YVec params = {0}, results = {0};
        bool has_default=false;
        bool *ro = y_alloc(y, f->params.size * sizeof(bool));
        for (size_t i = 0; i < f->params.size; ++i) {
            YParam *p = f->params.data[i];
            p->type = resolve(y, p->type, p->loc);
            ro[i] = p->readonly;
            y_push(y, &params, p->type);
            if (p->initial) {
                has_default=true;YEnv*saved=y->current;YFunction*active=y->active;
                while(y->current->parent&&y->current->parent!=y->prelude)y->current=y->current->parent;
                y->active=NULL;
                if(argument_match(y,p->initial,p->type,p->readonly,!f->external,&p->argument_field)<0)
                    y_fail(y,p->loc,"default argument has incompatible type or access");
                if(!default_without_calls(p->initial))y_fail(y,p->loc,"parameter default cannot call functions or construct objects");
                y->current=saved;y->active=active;
            } else if(has_default)y_fail(y,p->loc,"parameter after a default must also have a default");
        }
        for (size_t i = 0; i < f->results.size; ++i) {
            YType *t = resolve(y, f->results.data[i], loc);
            if (region(t) && !f->returns_position)
                y_fail(y, loc, "view return type forbidden");
            y_push(y, &results, t);
        }
        f->results = results;
        f->type = y_function_type(y, params, results, ro);
        YBinding *b = NULL;
        for (size_t i = 0; i < y->current->bindings.size; ++i) {
            YBinding *candidate = y->current->bindings.data[i];
            if (!strcmp(candidate->name, f->name))
                b = candidate;
        }
        if (b && !b->functions.size)
            y_fail(y, loc, "duplicate function name");
        if (!b)
            b = y_bind(y, y->current, f->name, loc);
        for (size_t i = 0; i < b->functions.size; ++i) {
            YFunction *other = b->functions.data[i];
            if (other->params.size != f->params.size || other->results.size != results.size)
                continue;
            bool same = true;
            for (size_t j = 0; j < f->params.size; ++j)
                if (((YParam *)other->params.data[j])->type != params.data[j])
                    same = false;
            for (size_t j = 0; j < results.size; ++j)
                if (other->results.data[j] != results.data[j])
                    same = false;
            if (same)
                y_fail(y, loc, "duplicate function signature");
        }
        y_push(y, &b->functions, f);
        b->type = f->type;
        if (f->owner && !n->op)
            y_push(y, &f->owner->methods, f);
        if (f->external) {
            if (source_y0(y))
                y_fail(y, loc, "extern is Y1-only");
        } else
            check_function(y, f);
        break;
    }
    case YN_TYPE: {
        YType *t = y_alloc(y, sizeof(*t));
        t->kind = n->is_class ? Y_CLASS : Y_STRUCT;
        t->name = n->name;
        t->scope = y_env(y, y->current, y->current->file);
        t->scope->owner = t;
        YBinding *b = y_bind(y, y->current, n->name, loc);
        b->type = t;
        b->is_type = true;
        n->type = t;
        YEnv *saved = y->current;
        y->current = t->scope;
        for (size_t i = 0; i < n->body.size; ++i) {
            YNode *member = n->body.data[i];
            if (member->kind == YN_VARIABLE) {
                YParam *field = y_alloc(y, sizeof(*field));
                field->name = member->name;
                field->type = resolve(y, member->syntax, member->token.loc);
                field->initial = member->a;
                field->readonly = member->readonly;
                field->loc = member->token.loc;
                if (region(field->type) || field->type == t && t->kind == Y_STRUCT)
                    y_fail(y, loc, "invalid field type");
                YBinding *fb = y_bind(y, y->current, field->name, loc);
                fb->type = field->type;
                fb->readonly = field->readonly;
                fb->initialized = true;
                y_push(y, &t->fields, field);
                if (field->initial)
                    require(y, field->initial, field->type, true);
            } else if (member->kind == YN_FUNCTION) {
                member->function->owner = t;
                check_stmt(y, member);
                if (member->op)
                    t->destructor = member->function;
            } else
                check_stmt(y, member);
        }
        y->current = saved;
        break;
    }
    case YN_IMPORT: {
        YEnv *module = y_import(y, y->current->file, n->path, loc);
        YBinding *b = y_bind(y, y->current, n->name, loc);
        YType *t = y_alloc(y, sizeof(*t));
        t->kind = Y_MODULE;
        t->name = n->name;
        b->type = t;
        b->value.type = t;
        b->value.module = module;
        n->module = module;
        n->binding = b;
        break;
    }
    case YN_ASSIGN:
        if (n->op && strcmp(n->op, "=")) {
            if (n->left.size != 1 || n->right.size != 1)
                y_fail(y, loc, "compound assignment requires one target and one value");
            YNode *target=n->left.data[0];YType *a=y_infer(y,target,NULL),*b=y_infer(y,n->right.data[0],a);
            if (!target->location || !target->writable)y_fail(y,loc,"assignment requires writable location");
            YNode operation={0};operation.kind=YN_BINARY;operation.token=n->token;operation.a=target;operation.b=n->right.data[0];
            operation.op=y_string(y,n->op,strlen(n->op)-1);
            if (b->kind==Y_STRUCT || b->kind==Y_CLASS)y_fail(y,loc,"compound assignment does not perform direct field matching");
            YType *result=y_infer(y,&operation,NULL);
            if (y_match(result,a)<0)y_fail(y,loc,"compound result cannot be implicitly converted to target");
            n->syntax=result;
            break;
        }
        if (n->left.size != n->right.size) {
            if (n->right.size != 1)
                y_fail(y, loc, "assignment arity mismatch");
            y_infer(y, n->right.data[0], NULL);
        }
        for (size_t i = 0; i < n->left.size; ++i) {
            YNode *target = n->left.data[i];
            if (target->kind == YN_NAME && !strcmp(target->name, "_"))
                continue;
            YType *t = y_infer(y, target, NULL);
            if (!target->location || !target->writable)
                y_fail(y, loc, "assignment requires writable location");
            if (n->left.size == n->right.size)
                require(y, n->right.data[i], t, true);
        }
        break;
    case YN_IF:
        require(y, n->a, y_type(y, "bool"), false);
        check_stmt(y, n->first);
        check_stmt(y, n->second);
        break;
    case YN_WHILE:
    case YN_FOR:
        check_stmt(y, n->kind == YN_FOR ? n->first : NULL);
        if (n->a)
            require(y, n->a, y_type(y, "bool"), false);
        ++y->loops;
        check_stmt(y, n->kind == YN_WHILE ? n->first : n->second);
        check_stmt(y, n->third);
        --y->loops;
        break;
    case YN_EACH: {
        YType *a = y_infer(y, n->a, NULL);
        if (a->kind != Y_ARRAY && a->kind != Y_STR)
            y_fail(y, loc, "foreach requires array or str");
        YType *item = a->kind == Y_STR ? y_type(y, "char") : a->element;
        if (a->kind == Y_ARRAY && a->rank > 1)
            item = y_array_type(y, a->element, a->shape + 1, a->rank - 1);
        each_target(y, n->first, item);
        ++y->loops;
        check_stmt(y, n->second);
        --y->loops;
        break;
    }
    case YN_SWITCH: {
        YType *t = y_infer(y, n->a, NULL);
        if (t->kind != Y_INT && t->kind != Y_BOOL && t->kind != Y_CHAR)
            y_fail(y, loc, "invalid switch type");
        YVec labels = {0};
        int defaults = 0;
        for (size_t i = 0; i < n->arms.size; ++i) {
            YNode *arm = n->arms.data[i];
            defaults += arm->fallback;
            for (size_t j = 0; j < arm->labels.size; ++j) {
                YNode *label = arm->labels.data[j];
                require(y, label, t, false);
                YInt value = const_int(y, label);
                for (size_t k = 0; k < labels.size; ++k)
                    if (!y_int_compare(value, *(YInt *)labels.data[k]))
                        y_fail(y, loc, "duplicate case value");
                YInt *stored = y_alloc(y, sizeof(*stored));
                *stored = value;
                y_push(y, &labels, stored);
            }
            check_stmt(y, arm);
        }
        if (defaults != 1)
            y_fail(y, loc, "switch requires exactly one default");
        break;
    }
    case YN_RETURN:
        if (!y->active || n->right.size != y->active->results.size)
            y_fail(y, loc, "return arity mismatch");
        if (y->active->returns_position) {
            YNode *value = n->right.data[0];
            YType *target = y->active->results.data[0];
            YType *actual = y_infer(y, value, target);
            bool array_view = region(target) && actual->kind == Y_ARRAY &&
                              actual->rank == target->rank && actual->element == target->element;
            if (!value->location || (actual != target && !array_view) ||
                (!y->active->result_readonly && !value->writable))
                y_fail(y, loc, "position return requires compatible location and access");
            if (owned_local(y, value)) y_fail(y, loc, "cannot return local position");
        } else
            for (size_t i = 0; i < n->right.size; ++i)
                require(y, n->right.data[i], y->active->results.data[i], true);
        break;
    case YN_BREAK:
    case YN_CONTINUE:
        if (!y->loops)
            y_fail(y, loc, "loop transfer outside loop");
        break;
    case YN_EMPTY:
        break;
    default:
        y_infer(y, n, NULL);
        break;
    }
}
void y_check(Y *y, YNode *n, YEnv *scope) {
    YEnv *saved = y->current;
    size_t first_function=y->functions.size;
    y->current = scope;
    check_stmt(y, n);
    if(y->warnings)for(size_t i=first_function;i<y->functions.size;++i){YFunction*f=y->functions.data[i];
        if(f->loc.file&&scope->file&&!strcmp(f->loc.file,scope->file)&&f->name[0]!='_'&&public_type(f->owner,0)&&!y_function_exported(f))
            fprintf(stderr,"%s:%d:%d: warning: function signature contains a private type; callable only within its module\n",f->loc.file,f->loc.line,f->loc.column);}
    y_prepare(y,n);
    y->current = saved;
}
