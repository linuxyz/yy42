#include "internal.h"
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <limits.h>
#include <string.h>
Y1Status y1_rt_wide(Y1Context *ctx,Y1String text,wchar_t **out) {
    if(text.size&&memchr(text.data,0,text.size)) return y1_rt_error(ctx,Y1_ERROR_ARGUMENT,"OS text contains NUL");
    if(text.size>INT_MAX) return y1_rt_error(ctx,Y1_ERROR_RANGE,"OS text too long");
    int n=text.size?MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,text.data,(int)text.size,NULL,0):0;
    if(!n&&text.size) return y1_rt_error(ctx,Y1_ERROR_UTF8,"invalid UTF-8");
    wchar_t *s=y1_alloc(ctx,((size_t)n+1)*sizeof(*s)); if(!s) return Y1_ERROR_MEMORY;
    if(n) MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,text.data,(int)text.size,s,n);
    *out=s; return Y1_OK;
}
Y1Status y1_rt_narrow(Y1Context *ctx,const wchar_t *text,Y1String *out) {
    size_t size=wcslen(text); if(size>INT_MAX) return y1_rt_error(ctx,Y1_ERROR_RANGE,"OS text too long");
    int n=size?WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,text,(int)size,NULL,0,NULL,NULL):0;
    if(!n&&size) return y1_rt_error(ctx,Y1_ERROR_UTF8,"invalid OS Unicode");
    char *s=y1_alloc(ctx,(size_t)n+1); if(!s) return Y1_ERROR_MEMORY;
    if(n) WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,text,(int)size,s,n,NULL,NULL);
    *out=(Y1String){s,(size_t)n}; return Y1_OK;
}
#endif
