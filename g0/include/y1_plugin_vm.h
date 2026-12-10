#ifndef Y1_PLUGIN_VM_H
#define Y1_PLUGIN_VM_H

/* Private adapter compiled into g0x-generated module libraries. */
#include "y1_aot.h"
#include "y1_plugin.h"
#include <stdlib.h>
#include <string.h>

typedef struct Y1PluginHandle {
    struct Y1PluginHandle *next;
    uint64_t id;
    YCell *cell;
    YValue root;
} Y1PluginHandle;

typedef struct {
    Y vm;
    void **objects;
    YVec borrowed;
    Y1PluginHandle *handles;
    bool failed;
} Y1PluginVM;

static inline bool y1_plugin_record_type(const YType *type) {
    return (type->kind == Y_STRUCT || type->kind == Y_CLASS) && type->scope && type->name;
}

static inline Y1PluginHandle **y1_plugin_handle(Y1PluginVM *state, uint64_t id) {
    Y1PluginHandle **handle = &state->handles;
    while (*handle && (*handle)->id != id) handle = &(*handle)->next;
    return handle;
}

static inline uint32_t y1_plugin_scalar_kind(const YType *type) {
    switch (type->kind) {
    case Y_BOOL: return Y1_PLUGIN_BOOL;
    case Y_CHAR: return Y1_PLUGIN_CHAR;
    case Y_FLOAT: return type->bits == 32 ? Y1_PLUGIN_F32 : Y1_PLUGIN_F64;
    case Y_INT: {
        uint32_t base = type->sign ? Y1_PLUGIN_I8 : Y1_PLUGIN_U8;
        switch (type->bits) {
        case 8: return base;
        case 16: return base + 1;
        case 32: return base + 2;
        case 64: return base + 3;
        default: return 0;
        }
    }
    default: return 0;
    }
}

static inline Y1PluginStatus y1_plugin_error(Y1PluginError *error, Y1PluginStatus status, const char *message) {
    if (error) snprintf(error->message, sizeof(error->message), "%s", message);
    return status;
}

static inline YInt y1_plugin_integer(const YType *type, const Y1PluginValue *value) {
    if (type->sign) return y1_int(value->as.signed_integer);
    uint64_t n = value->as.unsigned_integer;
    YInt result = {0};
    result.words[0] = (uint32_t)n;
    result.words[1] = (uint32_t)(n >> 32);
    return result;
}

static inline bool y1_plugin_array_size(const YParam *parameter, const Y1PluginArray *array, size_t *size) {
    YType *type = parameter->type;
    if (array->rank != type->rank || !array->shape ||
        array->element != y1_plugin_scalar_kind(type->element) ||
        (!parameter->readonly && !(array->flags & Y1_PLUGIN_ARRAY_WRITABLE)))
        return false;
    size_t capacity = SIZE_MAX / y_storage_size(type->element);
    *size = 1;
    for (size_t i = type->rank; i--;) {
        uint64_t length = array->shape[i];
        if (length > INT64_MAX || length > capacity ||
            (type->shape[i] >= 0 && length != (uint64_t)type->shape[i]) ||
            (length && *size > capacity / length))
            return false;
        *size *= (size_t)length;
    }
    return !*size || array->data != NULL;
}

static inline Y1PluginStatus Y1_PLUGIN_CALL y1_plugin_release_vm(void *opaque, uint64_t id, Y1PluginError *error) {
    Y1PluginVM *state = opaque;
    if (!state) return y1_plugin_error(error, Y1_PLUGIN_BAD_ARGUMENT, "module not initialized");
    if (state->failed) return y1_plugin_error(error, Y1_PLUGIN_RUNTIME_ERROR, "module state failed");
    Y1PluginHandle **slot = y1_plugin_handle(state, id);
    if (!*slot) return y1_plugin_error(error, Y1_PLUGIN_BAD_ARGUMENT, "invalid record handle");
    Y1PluginHandle *handle = *slot;
    *slot = handle->next;
    y1_free(y_runtime(&state->vm), handle);
    return y1_plugin_error(error, Y1_PLUGIN_OK, "");
}

static inline bool y1_plugin_check_argument(Y1PluginVM *state, const YParam *parameter, const Y1PluginValue *value) {
    YType *type = parameter->type;
    if (type->kind == Y_ARRAY) {
        size_t size;
        return value->kind == Y1_PLUGIN_ARRAY && y1_plugin_array_size(parameter, &value->as.array, &size);
    }
    if (y1_plugin_record_type(type)) {
        if (value->kind != Y1_PLUGIN_RECORD) return false;
        if (!value->as.unsigned_integer) return type->kind == Y_CLASS;
        Y1PluginHandle *handle = *y1_plugin_handle(state, value->as.unsigned_integer);
        return handle && handle->cell->type == type;
    }
    if (value->kind != y1_plugin_scalar_kind(type)) return false;
    if (type->kind == Y_INT) return y1_int_fits(y1_plugin_integer(type, value), type->bits, type->sign);
    if (type->kind == Y_BOOL) return value->as.unsigned_integer <= 1;
    if (type->kind == Y_CHAR) {
        uint64_t n = value->as.unsigned_integer;
        return n <= 0x110000 && (n < 0xd800 || n > 0xdfff);
    }
    return true;
}

static inline YValue y1_plugin_argument(Y1PluginVM *state, const YParam *parameter, const Y1PluginValue *value) {
    Y *y = &state->vm;
    YType *type = parameter->type;
    YValue result = {.type = type};
    switch (type->kind) {
    case Y_INT: result.integer = y1_plugin_integer(type, value); break;
    case Y_FLOAT: result.real = type->bits == 32 ? (float)value->as.real : value->as.real; break;
    case Y_BOOL: result.boolean = value->as.unsigned_integer != 0; break;
    case Y_CHAR: result.character = (uint32_t)value->as.unsigned_integer; break;
    case Y_ARRAY: {
        const Y1PluginArray *array = &value->as.array;
        size_t size;
        if (!y1_plugin_array_size(parameter, array, &size)) y_fail(y, parameter->loc, "invalid array argument");
        YAggregate *source = y_alloc(y, sizeof(*source));
        source->type = type;
        source->element = type->element;
        source->element_size = y_storage_size(type->element);
        source->size = source->capacity = size;
        source->data = array->data ? array->data : y_alloc(y, 1);
        YAggregate *view = y_array_view(y, source, 0, size);
        view->type = type;
        view->rank = type->rank;
        view->shape = y_alloc(y, type->rank * sizeof(*view->shape));
        for (size_t i = 0; i < type->rank; ++i) view->shape[i] = (int64_t)array->shape[i];
        y_array_layout(y, view);
        y_push(y, &state->borrowed, view);
        result.aggregate = view;
        break;
    }
    default: break;
    }
    return result;
}

static inline Y1PluginValue y1_plugin_result(Y1PluginVM *state, YValue result) {
    Y1PluginValue value = {0};
    value.kind = y1_plugin_scalar_kind(result.type);
    switch (result.type->kind) {
    case Y_INT: {
        uint64_t n = result.integer.words[0] | ((uint64_t)result.integer.words[1] << 32);
        if (!result.type->sign) value.as.unsigned_integer = n;
        else if (result.integer.negative)
            value.as.signed_integer = n == (UINT64_C(1) << 63) ? INT64_MIN : -(int64_t)n;
        else value.as.signed_integer = (int64_t)n;
        break;
    }
    case Y_FLOAT: value.as.real = result.real; break;
    case Y_BOOL: value.as.unsigned_integer = result.boolean; break;
    case Y_CHAR: value.as.unsigned_integer = result.character; break;
    case Y_STRUCT: case Y_CLASS: {
        static uint64_t next_id = 1;
        value.kind = Y1_PLUGIN_RECORD;
        if (result.aggregate) {
            Y *y = &state->vm;
            if (!next_id) y_fail(y, (YLoc){0}, "record handle space exhausted");
            Y1PluginHandle *handle = y_alloc(y, sizeof(*handle));
            handle->cell = y_cell(y, result, false);
            handle->next = state->handles;
            state->handles = handle;
            value.as.unsigned_integer = handle->id = next_id++;
        }
        break;
    }
    default: break;
    }
    return value;
}

static inline Y1PluginStatus y1_plugin_invoke_vm(
    Y1PluginVM *state, YFunction *function, const Y1PluginValue *arguments, uint32_t count,
    Y1PluginValue *results, uint32_t result_count, Y1PluginError *error) {
    if (state->failed) return y1_plugin_error(error, Y1_PLUGIN_RUNTIME_ERROR, "module state failed");
    if (count != function->params.size || result_count != function->results.size ||
        (count && !arguments) || (result_count && !results))
        return y1_plugin_error(error, Y1_PLUGIN_BAD_ARGUMENT, "argument or result count mismatch");
    for (size_t i = 0; i < count; ++i)
        if (!y1_plugin_check_argument(state, function->params.data[i], &arguments[i]))
            return y1_plugin_error(error, Y1_PLUGIN_BAD_ARGUMENT, "argument type, shape or access mismatch");

    Y *y = &state->vm;
    if (setjmp(y->failure)) {
        state->failed = true;
        for (size_t i = 0; i < state->borrowed.size; ++i)
            ((YAggregate *)state->borrowed.data[i])->storage_dead = true;
        return y1_plugin_error(error, Y1_PLUGIN_RUNTIME_ERROR, y->error);
    }
    YVec given = {0};
    size_t roots = y->temporaries.size;
    for (Y1PluginHandle *handle = state->handles; handle; handle = handle->next) {
        handle->root = y_cell_value(handle->cell);
        y_push(y, &y->temporaries, &handle->root);
    }
    YValue *values = y_alloc(y, (size_t)count * sizeof(*values));
    for (size_t i = 0; i < count; ++i) {
        const YParam *parameter = function->params.data[i];
        YCell *cell;
        if (arguments[i].kind == Y1_PLUGIN_RECORD) {
            Y1PluginHandle *handle = *y1_plugin_handle(state, arguments[i].as.unsigned_integer);
            values[i] = handle ? y_cell_value(handle->cell) : (YValue){.type = parameter->type};
            cell = handle && parameter->type->kind == Y_STRUCT
                 ? y_const_location(y, handle->cell, parameter->readonly, parameter->loc)
                 : y_cell(y, values[i], parameter->readonly);
        } else {
            values[i] = y1_plugin_argument(state, parameter, &arguments[i]);
            cell = y_cell(y, values[i], parameter->readonly);
        }
        y_push(y, &given, &values[i]);
        y_push(y, &given, cell);
    }
    y_call(y, function, given, NULL, function->loc);
    for (size_t i = 0; i < result_count; ++i)
        results[i] = y1_plugin_result(state, *(YValue *)y->results.data[i]);
    y->temporaries.size = roots;
    for (size_t i = 0; i < state->borrowed.size; ++i)
        y_end_storage(y, state->borrowed.data[i]);
    state->borrowed.size = 0;
    y1_free(y_runtime(y), values);
    y1_free(y_runtime(y), given.data);
    return y1_plugin_error(error, Y1_PLUGIN_OK, "");
}

#endif
