#include "internal.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#ifdef _WIN32
#include <winsock2.h>
#endif
struct Y1Allocation {
    Y1Allocation *previous, *next;
#if defined(_MSC_VER) && !defined(__clang__)
    _Alignas(16) unsigned char alignment[16];
#else
    max_align_t alignment;
#endif
    unsigned char bytes[];
};
static void *allocate(void *user, size_t n) { (void)user; return malloc(n); }
static void release(void *user, void *p) { (void)user; free(p); }
uint32_t y1_runtime_abi_version(void) { return Y1_RUNTIME_ABI_VERSION; }
const Y1RuntimeAPI *y1_runtime_api(uint32_t version) {
    static const Y1RuntimeAPI api = {
        Y1_RUNTIME_ABI_VERSION, sizeof(Y1RuntimeAPI), y1_alloc, y1_free, y1_error,
        y1_str_length, y1_str_reverse, y1_utf8_decode, y1_utf8_encode, y1_builtin_catalog, y1_std_api, y1_core_api
    };
    return version == api.abi_version ? &api : NULL;
}
Y1Context *y1_context_create(const Y1Allocator *allocator) {
    Y1Allocator a = allocator ? *allocator : (Y1Allocator){NULL, allocate, release};
    if (!a.allocate || !a.release) return NULL;
    Y1Context *ctx = a.allocate(a.user, sizeof(*ctx));
    if (!ctx) return NULL;
    memset(ctx, 0, sizeof(*ctx));
    ctx->allocator = a;
    ctx->random_state = 1;
    return ctx;
}
Y1Status y1_error_set(Y1Context *ctx, Y1Status status, const char *message) {
    snprintf(ctx->error, sizeof(ctx->error), "%s", message);
    return status;
}
const char *y1_error(const Y1Context *ctx) { return ctx->error; }
void *y1_alloc(Y1Context *ctx, size_t n) {
    size_t bytes = n ? n : 1;
    if (bytes > SIZE_MAX - sizeof(Y1Allocation)) {
        y1_rt_error(ctx, Y1_ERROR_MEMORY, "allocation overflow"); return NULL;
    }
    Y1Allocation *p = ctx->allocator.allocate(ctx->allocator.user, sizeof(*p) + bytes);
    if (!p) { y1_rt_error(ctx, Y1_ERROR_MEMORY, "out of memory"); return NULL; }
    memset(p, 0, sizeof(*p) + bytes);
    p->next = ctx->allocations;
    if (p->next) p->next->previous = p;
    ctx->allocations = p;
    return p->bytes;
}
void y1_free(Y1Context *ctx, void *pointer) {
    if (!pointer) return;
    Y1Allocation *p = (Y1Allocation *)((unsigned char *)pointer - offsetof(Y1Allocation, bytes));
    if (p->previous) p->previous->next = p->next;
    else ctx->allocations = p->next;
    if (p->next) p->next->previous = p->previous;
    ctx->allocator.release(ctx->allocator.user, p);
}
void y1_context_destroy(Y1Context *ctx) {
    if (!ctx) return;
    for (Y1Resource *r=ctx->resources;r;r=r->next) {
        bool closed; y1_resource_close(ctx,r,&closed);
    }
#ifdef _WIN32
    if(ctx->sockets_started) WSACleanup();
#endif
    while (ctx->allocations) y1_free(ctx, ctx->allocations->bytes);
    Y1Allocator a = ctx->allocator;
    a.release(a.user, ctx);
}

Y1Status y1_rt_error(Y1Context *ctx,Y1Status status,const char *message) { return y1_error_set(ctx,status,message); }
void y1_rt_resource_init(Y1Context *ctx,Y1Resource *r,int kind,bool (*close)(Y1Resource *)) {
    r->owner=ctx; r->kind=kind; r->close=close; r->next=ctx->resources; ctx->resources=r;
}
Y1Status y1_rt_resource_check(Y1Context *ctx,Y1Resource *r,int kind,bool closed) {
    if(!r || r->owner!=ctx || r->kind!=kind || (!closed&&r->closed))
        return y1_rt_error(ctx,Y1_ERROR_ARGUMENT,kind==Y1_RESOURCE_FILE?"invalid or closed file handle":
            kind==Y1_RESOURCE_DIRECTORY?"invalid or closed directory handle":
            kind==Y1_RESOURCE_CHILD?"invalid or completed process handle":"invalid or closed socket handle");
    return Y1_OK;
}
Y1Status y1_resource_close(Y1Context *ctx,Y1Resource *r,bool *out) {
    if(!r||r->owner!=ctx) return y1_rt_error(ctx,Y1_ERROR_ARGUMENT,"invalid resource handle");
    *out=!r->closed&&r->close(r); r->closed=true; return Y1_OK;
}
Y1Status y1_rt_copy(Y1Context *ctx,Y1String text,Y1String *out) {
    if(text.size==SIZE_MAX) return y1_rt_error(ctx,Y1_ERROR_MEMORY,"allocation overflow");
    char *s=y1_alloc(ctx,text.size+1); if(!s) return Y1_ERROR_MEMORY;
    if(text.size) memcpy(s,text.data,text.size); *out=(Y1String){s,text.size}; return Y1_OK;
}
Y1Status y1_rt_validate(Y1Context *ctx,Y1String text) {
    size_t at=0; uint32_t scalar;
    while(at<text.size) {Y1Status s=y1_utf8_decode(ctx,text,&at,&scalar); if(s) return s;}
    return Y1_OK;
}
Y1Status y1_rt_os_text(Y1Context *ctx,Y1String text,char **out) {
    if(text.size&&memchr(text.data,0,text.size)) return y1_rt_error(ctx,Y1_ERROR_ARGUMENT,"OS text contains NUL");
    Y1Status status=y1_rt_validate(ctx,text); if(status) return status;
    Y1String copy; status=y1_rt_copy(ctx,text,&copy); if(!status) *out=(char *)copy.data; return status;
}
