#include "yy42.h"
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <limits.h>
#include "platform.h"

Y1Context *y_runtime(Y *y) {
    if (!y->runtime) {
        y->runtime = y1_context_create(NULL);
        if (!y->runtime) y_fail(y, (YLoc){0}, "out of memory");
    }
    return y->runtime;
}
void y_runtime_check(Y *y, Y1Status status, YLoc loc) {
    if (status != Y1_OK) y_fail(y, loc, "%s", y1_error(y_runtime(y)));
}
void *y_alloc(Y *y, size_t n) {
    void *out = y1_alloc(y_runtime(y), n);
    if (!out) y_fail(y, (YLoc){0}, "%s", y1_error(y->runtime));
    return out;
}
char *y_string(Y *y, const char *s, size_t n) {
    char *p = y_alloc(y, n + 1);
    memcpy(p, s, n);
    return p;
}
void y_push(Y *y, YVec *v, void *item) {
    if (v->size == v->capacity) {
        size_t n = v->capacity ? v->capacity * 2 : 8;
        if (n < v->capacity || n > SIZE_MAX / sizeof(void *))
            y_fail(y, (YLoc){0}, "vector capacity overflow");
        void **p = y_alloc(y, n * sizeof(*p));
        if (v->size)
            memcpy(p, v->data, v->size * sizeof(*p));
        v->data = p;
        v->capacity = n;
    }
    v->data[v->size++] = item;
}
_Noreturn void y_fail(Y *y, YLoc loc, const char *format, ...) {
    va_list ap;
    va_start(ap, format);
    vsnprintf(y->error, sizeof(y->error), format, ap);
    va_end(ap);
    y->error_loc = loc;
    y->each = NULL;
    y->saved_location_node=NULL;y->saved_location_cell=NULL;
    if(y->scalar_context) y_flush_scalar(y);
    y->scalar_running=false;++y->scalar_epoch;
    longjmp(y->failure, 1);
}
void y_destroy(Y *y) {
    y_native_close(y);
    y1_context_destroy(y->runtime);
    y->runtime = NULL;
}
YText y_read(Y *y, const char *path) {
    FILE *f = y_open_file(y, (YText){(char *)path, strlen(path)}, "rb");
    if (!f)
        y_fail(y, (YLoc){path, 1, 1}, "[E1902] cannot read source file");
    if (fseek(f, 0, SEEK_END) || ftell(f) < 0) {
        fclose(f);
        y_fail(y, (YLoc){path, 1, 1}, "cannot size source");
    }
    long n = ftell(f);
    rewind(f);
    char *p = y_alloc(y, (size_t)n + 1);
    size_t got = fread(p, 1, (size_t)n, f);
    bool failed = ferror(f) != 0;
    fclose(f);
    if (failed || got != (size_t)n)
        y_fail(y, (YLoc){path, 1, 1}, "cannot read source");
    return (YText){p, got};
}
bool y_text_eq(YText a, YText b) {
    return a.size == b.size && !memcmp(a.data, b.data, a.size);
}
uint32_t y_decode(Y *y, YText text, size_t *offset, YLoc loc) {
    uint32_t scalar;
    y_runtime_check(y, y1_utf8_decode(y_runtime(y), (Y1String){text.data,text.size}, offset, &scalar), loc);
    return scalar;
}
YText y_utf8(Y *y, const uint32_t *s, size_t n) {
    Y1String out;
    y_runtime_check(y, y1_utf8_encode(y_runtime(y), s, n, &out), (YLoc){0});
    return (YText){(char *)out.data,out.size};
}
