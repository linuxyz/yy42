#include "yy42.h"
#include "y1_aot.h"
#include <string.h>
#include <math.h>
#include <stdlib.h>
#include <inttypes.h>

YCell *y_cell(Y *y, YValue v, bool readonly) {
    YCell *c = y_alloc(y, sizeof(*c));
    y_cell_set(c,v);
    c->alive = true;
    c->readonly = readonly;
    return c;
}
void y_append(Y *y, YAggregate *a, YValue v) {
    if (a->size >= INT32_MAX)
        y_fail(y, (YLoc){0}, "array length overflow");
    if (a->size == a->capacity) {
        size_t n = a->capacity ? a->capacity * 2 : 8;
        YCell **p = y_alloc(y, n * sizeof(*p));
        if (a->size)
            memcpy(p, a->items, a->size * sizeof(*p));
        a->items = p;
        a->capacity = n;
    }
    a->items[a->size++] = y_cell(y, v, false);
    if (a->rank == 1)
        a->shape[0] = (int64_t)a->size;
}
YValue y_default(Y *y, YType *t) {
    YValue v = {0};
    v.type = t;
    v.character = 0x110000;
    if (t->kind == Y_STR)
        v.text = (YText){"", 0};
    if (t->kind == Y_ARRAY || t->kind == Y_STRUCT) {
        v.aggregate = y_alloc(y, sizeof(*v.aggregate));
        if (t->kind == Y_ARRAY) {
            YAggregate *a = v.aggregate;
            if (t->shape[0] == -1)
                y_fail(y, (YLoc){0}, "cannot instantiate view");
            a->rank = t->rank;
            a->shape = y_alloc(y, a->rank * sizeof(*a->shape));
            size_t size = 1;
            for (size_t i = 0; i < a->rank; ++i) {
                int64_t n = t->shape[i] < 0 ? 0 : t->shape[i];
                a->shape[i] = n;
                if (n && size > SIZE_MAX / (size_t)n)
                    y_fail(y, (YLoc){0}, "array allocation overflow");
                size *= (size_t)n;
            }
            if (size > 100000000)
                y_fail(y, (YLoc){0}, "array allocation exceeds memory limit");
            a->capacity = a->size = size;
            a->items = y_alloc(y, size * sizeof(*a->items));
            for (size_t i = 0; i < size; ++i)
                a->items[i] = y_cell(y, y_default(y, t->element), false);
        } else
            for (size_t i = 0; i < t->fields.size; ++i) {
                YParam *f = t->fields.data[i];
                YValue item = f->initial ? y_convert(y, y_eval(y, f->initial), f->type, f->loc)
                                         : y_default(y, f->type);
                y_append(y, v.aggregate, y_copy(y, item));
            }
    }
    return v;
}
YValue y_copy(Y *y, YValue v) {
    YValue out = v;
    if ((v.type->kind == Y_STRUCT || v.type->kind == Y_ARRAY) && v.aggregate) {
        YAggregate *a = y_alloc(y, sizeof(*a));
        out.aggregate = a;
        a->rank = v.aggregate->rank;
        a->shape = y_alloc(y, a->rank * sizeof(*a->shape));
        memcpy(a->shape, v.aggregate->shape, a->rank * sizeof(*a->shape));
        a->size = a->capacity = v.aggregate->size;
        a->items = y_alloc(y, a->size * sizeof(*a->items));
        for (size_t i = 0; i < a->size; ++i) {
            if (!v.aggregate->items[i]->alive)
                y_fail(y, (YLoc){0}, "invalidated interior binding");
            a->items[i] = y_cell(y, y_copy(y, v.aggregate->items[i]->value), false);
        }
    }
    return out;
}
void y_end_storage(YAggregate *a) {
    if (!a || a->storage_dead) return;
    a->storage_dead = true;
    for (size_t i = 0; i < a->size; ++i) {
        a->items[i]->alive = false;
        y_invalidate(a->items[i]->value);
    }
}
void y_invalidate(YValue value) {
    if (value.type && (value.type->kind == Y_STRUCT || value.type->kind == Y_ARRAY))
        y_end_storage(value.aggregate);
}
void y_write(Y *y, YCell *cell, YValue v, YLoc loc) {
    if ((y->native_checks & Y_CHECK_LIFETIME) && (!cell || !cell->alive))
        y_fail(y, loc, "invalidated interior binding");
    if (cell->readonly)
        y_fail(y, loc, "write through const binding");
    if (cell->alias) { y_write(y, cell->alias, v, loc); return; }
    YValue old = cell->value;
    if ((y->native_checks & Y_CHECK_LIFETIME) && old.aggregate && old.aggregate->storage_dead)
        y_fail(y, loc, "invalidated interior binding");
    if (old.type->kind == Y_ARRAY && v.type->kind == Y_ARRAY && v.type->shape[0] == -1) {
        if ((y->native_checks & Y_CHECK_SHAPE) && (old.aggregate->rank != v.aggregate->rank ||
            memcmp(old.aggregate->shape, v.aggregate->shape, old.aggregate->rank * sizeof(int64_t))))
            y_fail(y, loc, "array view shape mismatch");
        YValue snapshot = y_copy(y, v);
        for (size_t i = 0; i < old.aggregate->size; ++i)
            y_write(y, old.aggregate->items[i], snapshot.aggregate->items[i]->value, loc);
        return;
    }
    if (old.type->kind == Y_STRUCT && v.aggregate) {
        for (size_t i = 0; i < old.aggregate->size; ++i)
            y_write(y, old.aggregate->items[i], v.aggregate->items[i]->value, loc);
        return;
    }
    YValue replacement = y_copy(y, v);
    if (old.type->kind == Y_ARRAY) y_invalidate(old);
    y_cell_set(cell,replacement);
}
YValue y_convert(Y *y, YValue v, YType *t, YLoc loc) {
    if (v.type == t)
        return v;
    if (v.type->kind == Y_NIL)
        return y_default(y, t);
    if (v.type->kind == Y_FUNCTION && y_match(v.type, t) >= 0) {
        v.type = t;
        return v;
    }
    if (v.type->kind == Y_ARRAY && t->kind == Y_ARRAY && v.type->element == t->element &&
        v.type->rank == t->rank) {
        if (t->shape[0] == -1) {
            v.type = t;
            return v;
        }
        if (v.type->shape[0] == -1) {
            if ((y->native_checks & Y_CHECK_SHAPE) && t->shape[0] != -2 &&
                memcmp(t->shape, v.aggregate->shape, t->rank * sizeof(int64_t)))
                y_fail(y, loc, "array copy shape mismatch");
            v = y_copy(y, v);
            v.type = t;
            return v;
        }
    }
    if (t->kind == Y_STR && v.type->kind == Y_RESOURCE) {
        if (!v.aggregate || !v.aggregate->native)
            y_fail(y, loc, "nil C string");
        char *text = v.aggregate->native;
        YText string = {text, strlen(text)};
        size_t at = 0;
        while (at < string.size)
            y_decode(y, string, &at, loc);
        v.type = t;
        v.text = (YText){y_string(y, text, string.size), string.size};
        v.aggregate = NULL;
        return v;
    }
    if (t->kind == Y_RESOURCE && v.type->kind == Y_STR) {
        size_t at = 0, units = 0;
        uint16_t *buffer = y_alloc(y, (v.text.size * 2) + 6);
        while (at < v.text.size) {
            uint32_t ch = y_decode(y, v.text, &at, loc);
            if (ch < 65536)
                buffer[2 + units++] = (uint16_t)ch;
            else {
                ch -= 65536;
                buffer[2 + units++] = (uint16_t)(0xd800 + (ch >> 10));
                buffer[2 + units++] = (uint16_t)(0xdc00 + (ch & 1023));
            }
        }
        uint32_t bytes = (uint32_t)units * 2;
        memcpy(buffer, &bytes, 4);
        v.type = t;
        v.aggregate = y_alloc(y, sizeof(*v.aggregate));
        v.aggregate->native = buffer + 2;
        v.aggregate->native_kind = "bstr";
        v.aggregate->type = t;
        y_push(y, &y->objects, v.aggregate);
        return v;
    }
    if (t->kind == Y_INT) {
        if (v.type->kind == Y_FLOAT)
            v.integer = y_int_from_real(y, v.real, loc);
        else if (v.type->kind == Y_BOOL)
            v.integer = y_int(v.boolean);
        else if (v.type->kind == Y_CHAR) {
            if (v.character == 0x110000)
                y_fail(y, loc, "empty character has no codepoint");
            v.integer = y_int(v.character);
        } else if (v.type->kind != Y_INT)
            y_fail(y, loc, "unsupported integer conversion");
        if ((y->native_checks & Y_CHECK_OVERFLOW) && !y_int_fits(v.integer, t->bits, t->sign))
            y_fail(y, loc, "integer overflow or conversion outside target range");
        v.type = t;
        return v;
    }
    if (t->kind == Y_FLOAT && (v.type->kind == Y_INT || v.type->kind == Y_FLOAT)) {
        double n = v.type->kind == Y_INT ? y_int_real(v.integer) : v.real;
        if (t->bits == 32)
            n = (double)(float)n;
        if ((y->native_checks & Y_CHECK_FINITE) && !isfinite(n))
            y_fail(y, loc, "non-finite float conversion");
        if (v.type->kind == Y_INT && y_int_compare(y_int_from_real(y, n, loc), v.integer))
            y_fail(y, loc, "inexact integer to float conversion");
        v.type = t;
        v.real = n == 0 ? 0 : n;
        return v;
    }
    if (t->kind == Y_CHAR && v.type->kind == Y_INT) {
        if (v.integer.negative || !y_int_fits(v.integer, 21, false))
            y_fail(y, loc, "invalid Unicode scalar");
        uint32_t c = v.integer.words[0];
        if (c > 0x10ffff || (c >= 0xd800 && c <= 0xdfff))
            y_fail(y, loc, "invalid Unicode scalar");
        v.type = t;
        v.character = c;
        return v;
    }
    if (t->kind == Y_STR && v.type->kind == Y_CHAR) {
        v.text = y_utf8(y, &v.character, v.character == 0x110000 ? 0 : 1);
        v.type = t;
        return v;
    }
    if (t->kind == Y_ARRAY && v.type->kind == Y_STR) {
        YValue out = y_default(y, t);
        for (size_t i = 0; i < v.text.size; ++i) {
            YValue b = {0};
            b.type = t->element;
            b.integer = y_int((unsigned char)v.text.data[i]);
            y_append(y, out.aggregate, b);
        }
        return out;
    }
    if (t->kind == Y_STR && v.type->kind == Y_ARRAY) {
        char *bytes = y_alloc(y, v.aggregate->size + 1);
        for (size_t i = 0; i < v.aggregate->size; ++i)
            bytes[i] = (char)v.aggregate->items[i]->value.integer.words[0];
        YText text = {bytes, v.aggregate->size};
        size_t at = 0;
        while (at < text.size)
            y_decode(y, text, &at, loc);
        v.type = t;
        v.text = text;
        v.aggregate = NULL;
        return v;
    }
    y_fail(y, loc, "unsupported conversion");
}
typedef struct {
    YAggregate *a, *b;
} EqualPair;
static bool equal_inner(Y *y, YValue a, YValue b, YVec *seen) {
    if (a.type->kind == Y_NIL || b.type->kind == Y_NIL) {
        YValue v = a.type->kind == Y_NIL ? b : a;
        return !v.aggregate && !v.function;
    }
    if(a.type->kind==Y_INT&&b.type->kind==Y_INT)return !y_int_compare(a.integer,b.integer);
    if((a.type->kind==Y_INT||a.type->kind==Y_FLOAT)&&(b.type->kind==Y_INT||b.type->kind==Y_FLOAT)){
        double left=a.type->kind==Y_INT?y_int_real(a.integer):a.real;
        double right=b.type->kind==Y_INT?y_int_real(b.integer):b.real;return left==right;
    }
    if (a.type != b.type) {
        if (y_match(a.type, b.type) >= 0)
            a = y_convert(y, a, b.type, (YLoc){0});
        else if (y_match(b.type, a.type) >= 0)
            b = y_convert(y, b, a.type, (YLoc){0});
        else
            return false;
    }
    switch (a.type->kind) {
    case Y_INT:
        return !y_int_compare(a.integer, b.integer);
    case Y_FLOAT:
        return a.real == b.real;
    case Y_BOOL:
        return a.boolean == b.boolean;
    case Y_CHAR:
        return a.character == b.character;
    case Y_STR:
        return y_text_eq(a.text, b.text);
    case Y_FUNCTION:
        if (a.function != b.function)
            return false;
        if (!a.receiver || !b.receiver)
            return a.receiver == b.receiver;
        if (a.receiver->value.type->kind == Y_CLASS)
            return a.receiver->value.aggregate == b.receiver->value.aggregate;
        return a.receiver == b.receiver;
    case Y_CLASS:
        if (a.aggregate == b.aggregate)
            return true;
        if (!a.aggregate || !b.aggregate)
            return false;
        for (size_t i = 0; i < seen->size; ++i) {
            EqualPair *p = seen->data[i];
            if (p->a == a.aggregate && p->b == b.aggregate)
                return true;
        }
        EqualPair *pair = y_alloc(y, sizeof(*pair));
        *pair = (EqualPair){a.aggregate, b.aggregate};
        y_push(y, seen, pair); /* fall through */
    case Y_STRUCT:
    case Y_ARRAY:
        if (a.aggregate->size != b.aggregate->size)
            return false;
        if (a.aggregate->rank != b.aggregate->rank ||
            memcmp(a.aggregate->shape, b.aggregate->shape, a.aggregate->rank * sizeof(int64_t)))
            return false;
        for (size_t i = 0; i < a.aggregate->size; ++i)
            if (!equal_inner(y, a.aggregate->items[i]->value, b.aggregate->items[i]->value, seen))
                return false;
        return true;
    case Y_RESOURCE:
        return (a.aggregate ? a.aggregate->native : NULL) ==
               (b.aggregate ? b.aggregate->native : NULL);
    default:
        return a.aggregate == b.aggregate;
    }
}
bool y_equal(Y *y, YValue a, YValue b) {
    YVec seen = {0};
    return equal_inner(y, a, b, &seen);
}
YText y_display(Y *y, YValue v) {
    char out[96];
    switch (v.type->kind) {
    case Y_INT:
        return y_int_text(y, v.integer);
    case Y_FLOAT:
        snprintf(out, sizeof(out), "%.17g", v.real);
        return (YText){y_string(y, out, strlen(out)), strlen(out)};
    case Y_BOOL:
        return (YText){v.boolean ? "true" : "false", v.boolean ? 4 : 5};
    case Y_CHAR:
        return y_utf8(y, &v.character, v.character == 0x110000 ? 0 : 1);
    case Y_STR:
        return v.text;
    case Y_NIL:
        return (YText){"nil", 3};
    default:
        return (YText){"<value>", 7};
    }
}
