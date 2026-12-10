#include "internal.h"
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <io.h>
#else
#include <unistd.h>
#endif
char *y1_rt_string(Y1Context *ctx,const char *s,size_t n) {
    Y1String out; return y1_rt_copy(ctx,(Y1String){s,n},&out)?NULL:(char *)out.data;
}
Y1Status y1_context_set_args(Y1Context *ctx,Y1Strings args) {
    if(args.size>SIZE_MAX/sizeof(Y1String)) return y1_rt_error(ctx,Y1_ERROR_MEMORY,"allocation overflow");
    Y1String *copy=y1_alloc(ctx,args.size*sizeof(*copy)); if(!copy) return Y1_ERROR_MEMORY;
    size_t i=0; Y1Status status=Y1_OK;
    for(;i<args.size;++i) {status=y1_rt_validate(ctx,args.data[i]); if(status) break; status=y1_rt_copy(ctx,args.data[i],copy+i); if(status) break;}
    if(status) {for(size_t j=0;j<i;++j) y1_free(ctx,(void *)copy[j].data); y1_free(ctx,copy); return status;}
    for(size_t j=0;j<ctx->args.size;++j) y1_free(ctx,(void *)ctx->args.data[j].data);
    y1_free(ctx,(void *)ctx->args.data); ctx->args=(Y1Strings){copy,args.size}; return Y1_OK;
}
Y1Status y1_process_args(Y1Context *ctx,Y1Strings *out) {*out=ctx->args; return Y1_OK;}
Y1Status y1_process_executable(Y1Context *ctx, Y1String *out) {
#ifdef _WIN32
    wchar_t path[32768];
    DWORD length = GetModuleFileNameW(NULL, path, sizeof(path) / sizeof(*path));
    if (length && length < sizeof(path) / sizeof(*path))
        return y1_rt_narrow(ctx, path, out);
#else
    char path[4096];
    ssize_t length = readlink("/proc/self/exe", path, sizeof(path));
    if (length >= 0 && (size_t)length < sizeof(path)) {
        Y1String text = {path, (size_t)length};
        Y1Status status = y1_rt_validate(ctx, text);
        return status ? status : y1_rt_copy(ctx, text, out);
    }
#endif
    return y1_rt_error(ctx, Y1_ERROR_IO, "cannot resolve the process executable");
}
Y1Status y1_process_is_terminal(Y1Context *ctx,int32_t fd,bool *out) {
    if(fd<0||fd>2) return y1_rt_error(ctx,Y1_ERROR_ARGUMENT,"terminal stream must be 0, 1 or 2");
#ifdef _WIN32
    *out=_isatty(fd)!=0;
#else
    *out=isatty(fd)!=0;
#endif
    return Y1_OK;
}
Y1Status y1_process_pid(Y1Context *ctx,uint64_t *out) {
    (void)ctx;
#ifdef _WIN32
    *out=GetCurrentProcessId();
#else
    *out=(uint64_t)getpid();
#endif
    return Y1_OK;
}
Y1Status y1_process_env(Y1Context *ctx,Y1String key,Y1String *out,bool *present) {
#ifdef _WIN32
    wchar_t *wide; Y1Status status=y1_rt_wide(ctx,key,&wide); if(status) return status;
    SetLastError(0); DWORD n=GetEnvironmentVariableW(wide,NULL,0);
    *present=n!=0||GetLastError()!=ERROR_ENVVAR_NOT_FOUND;
    wchar_t *buffer=y1_alloc(ctx,((size_t)n+1)*sizeof(*buffer)); if(!buffer) {y1_free(ctx,wide); return Y1_ERROR_MEMORY;}
    if(n) {
        DWORD got=GetEnvironmentVariableW(wide,buffer,n);
        if(got>=n) {y1_free(ctx,buffer); y1_free(ctx,wide); return y1_rt_error(ctx,Y1_ERROR_IO,"environment changed during read");}
    }
    status=y1_rt_narrow(ctx,buffer,out); y1_free(ctx,buffer); y1_free(ctx,wide); return status;
#else
    char *name; Y1Status status=y1_rt_os_text(ctx,key,&name); if(status) return status;
    const char *value=getenv(name); y1_free(ctx,name); *present=value!=NULL;
    Y1String text={value?value:"",value?strlen(value):0}; status=y1_rt_validate(ctx,text); return status?status:y1_rt_copy(ctx,text,out);
#endif
}
Y1Status y1_process_run(Y1Context *ctx,Y1Strings args,Y1String input,Y1String directory,Y1ProcessResult *out) {
    Y1Status status=y1_rt_validate(ctx,input); if(status) return status;
    Y1ProcessResult result; status=y1_process_run_bytes(ctx,args,(Y1Bytes){(const unsigned char *)input.data,input.size},directory,&result); if(status) return status;
    status=y1_rt_validate(ctx,(Y1String){(const char *)result.output.data,result.output.size});
    if(!status) status=y1_rt_validate(ctx,(Y1String){(const char *)result.error.data,result.error.size});
    if(status) {y1_free(ctx,(void *)result.output.data); y1_free(ctx,(void *)result.error.data);} else *out=result;
    return status;
}
