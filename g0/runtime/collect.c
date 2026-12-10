#include "yy42.h"
#include <string.h>
#include <stdlib.h>
#include "platform.h"

/* Borrowed interior locations do not retain their owning object. */
typedef struct { Y *y; } Trace;
static void mark_value(Trace *, YValue);
static void mark_cell(Trace *trace, YCell *cell) {
    if (!y_cell_alive(cell))
        return;
    if (cell->alias) mark_cell(trace, cell->alias);
    else mark_value(trace,y_cell_value(cell));
}

static void mark_value(Trace *trace, YValue v) {
    if (v.receiver && v.function && v.function->owner && v.function->owner->kind == Y_CLASS)
        mark_cell(trace, v.receiver);
    if (!v.aggregate || !y_storage_alive(v.aggregate))
        return;
    YAggregate *a = v.aggregate;
    if (v.type->kind == Y_CLASS || v.type->kind == Y_RESOURCE) {
        if (a->marked || a->closed)
            return;
        a->marked = true;
    }
    if (a->element && (a->element->kind == Y_INT || a->element->kind == Y_FLOAT ||
                      a->element->kind == Y_BOOL || a->element->kind == Y_CHAR ||
                      a->element->kind == Y_STR))
        return;
    for (size_t i = 0; i < a->size; ++i)
        if (a->element || a->items[i]->alive)
            mark_value(trace, y_item_value(a,i));
}
static void mark_env(Trace *trace, YEnv *env) {
    for (; env; env = env->parent)
        for (size_t i = 0; i < env->bindings.size; ++i)
            if (!((YBinding *)env->bindings.data[i])->borrowed)
                mark_cell(trace, ((YBinding *)env->bindings.data[i])->cell);
}
static void roots(Y *y) {
    Trace trace={0}; trace.y=y;
    mark_env(&trace,y->globals); mark_env(&trace,y->current);
    for(size_t i=0;i<y->frames.size;++i) mark_env(&trace,y->frames.data[i]);
    for(size_t i=0;i<y->modules.size;++i) mark_env(&trace,((YModule *)y->modules.data[i])->scope);
    for(size_t i=0;i<y->temporaries.size;++i) mark_value(&trace,*(YValue *)y->temporaries.data[i]);
    if(y->receiver && y->receiver->type->kind == Y_CLASS) mark_cell(&trace,y->receiver);
}

static void discard_closed(Y *y) {
    size_t count=0;
    for(size_t i=0;i<y->objects.size;++i) {
        YAggregate *object=y->objects.data[i];
        if(!object->closed) y->objects.data[count++]=object;
    }
    /* Arena storage stays valid so stale bindings still fail deterministically. */
    y->objects.size=count;
}
void y_collect(Y *y, bool final) {
    if (y->collecting)
        return;
    y->collecting = true;
    do {
        for (size_t i = 0; i < y->objects.size; ++i)
            ((YAggregate *)y->objects.data[i])->marked = false;
        if (!final)
            roots(y);
        YVec batch = {0};
        for (size_t i = y->objects.size; i--;) {
            YAggregate *a = y->objects.data[i];
            if (!a->closed && (final || !a->marked)) {
                a->finalizing = true;
                y_push(y, &batch, a);
            }
        }
        if (!batch.size) {
            discard_closed(y);
            break;
        }
        for (size_t i = 0; i < batch.size; ++i) {
            YAggregate *a = batch.data[i];
            if (a->type && a->type->kind == Y_CLASS && a->type->destructor) {
                YValue value = {0};
                value.type = a->type;
                value.aggregate = a;
                YCell *receiver = y_cell(y, value, false);
                y_call(y, a->type->destructor, (YVec){0}, receiver, (YLoc){0});
            }
        }
        bool resurrected = false;
        if (!final) {
            for (size_t i = 0; i < y->objects.size; ++i)
                ((YAggregate *)y->objects.data[i])->marked = false;
            roots(y);
            for (size_t i = 0; i < batch.size; ++i)
                if (((YAggregate *)batch.data[i])->marked)
                    resurrected = true;
        }
        for (size_t i = 0; i < batch.size; ++i) {
            YAggregate *a = batch.data[i];
            if (a->release && a->native) {
                YValue *v = y_alloc(y, sizeof(*v));
                v->type = y_type(y, "class");
                v->aggregate = a;
                YVec arguments = {0};
                y_push(y, &arguments, v);
                y_push(y, &arguments, y_cell(y, *v, false));
                y_call(y, a->release, arguments, NULL, (YLoc){0});
            }
            if(a->native_kind&&a->native&&(!strcmp(a->native_kind,"file")||!strcmp(a->native_kind,"directory")||
                                         !strcmp(a->native_kind,"socket")||!strcmp(a->native_kind,"process"))) {
                bool closed; y_runtime_check(y,y1_resource_close(y_runtime(y),a->native,&closed),(YLoc){0});
            }
            a->closed = true;
            a->finalizing = false;
            y_end_storage(y,a);
        }
        discard_closed(y);
        if (resurrected) {
            y->collecting = false;
            y_fail(y, (YLoc){0}, "destructor resurrected an object");
        }
    } while (final);
    y->collecting = false;
}

void y_collect_step(Y *y) {
    bool running = y->scalar_running;
    y->scalar_running = false;
    y_collect(y, false);
    y->scalar_running = running;
    ++y->scalar_epoch;
    // Charge at least one statement per retained object before tracing it again.
    uint64_t interval = y->objects.size > 128 ? y->objects.size : 128;
    y->next_collection = interval <= UINT64_MAX - y->steps ? y->steps + interval : UINT64_MAX;
}
