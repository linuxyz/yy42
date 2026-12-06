#include "internal.h"
#include <stdio.h>
#include <string.h>
Y1Status y1_io_console_in(Y1Context *,Y1String *,bool *);
void y1_context_set_streams(Y1Context *ctx,const Y1Streams *streams) {
    ctx->streams=streams?*streams:(Y1Streams){0};
}
Y1Status y1_io_in(Y1Context *ctx,Y1String *out,bool *more) {
    Y1Status status=ctx->streams.readline?ctx->streams.readline(ctx->streams.user,ctx,out,more):y1_io_console_in(ctx,out,more);
    return status?status:y1_rt_validate(ctx,*out);
}
static Y1Status write_text(Y1Context *ctx,Y1String text,bool error) {
    Y1Status status=y1_rt_validate(ctx,text); if(status) return status;
    if(ctx->streams.write) return ctx->streams.write(ctx->streams.user,ctx,error,text);
    FILE *f=error?stderr:stdout;
    if((text.size&&fwrite(text.data,1,text.size,f)!=text.size)||fflush(f)) return y1_rt_error(ctx,Y1_ERROR_IO,"output failed");
    return Y1_OK;
}
Y1Status y1_io_out(Y1Context *ctx,Y1String text) { return write_text(ctx,text,false); }
Y1Status y1_io_err(Y1Context *ctx,Y1String text) { return write_text(ctx,text,true); }
static Y1Status write_integer(Y1Context *ctx,int32_t value,bool error) {
    char buffer[32]; int n=snprintf(buffer,sizeof(buffer),"%d",(int)value);
    return write_text(ctx,(Y1String){buffer,(size_t)n},error);
}
Y1Status y1_io_out_i32(Y1Context *ctx,int32_t value) { return write_integer(ctx,value,false); }
Y1Status y1_io_err_i32(Y1Context *ctx,int32_t value) { return write_integer(ctx,value,true); }
Y1Status y1_assert(Y1Context *ctx,bool condition,Y1String message) {
    if(condition) return Y1_OK;
    size_t n=message.size<sizeof(ctx->error)-1?message.size:sizeof(ctx->error)-1;
    if(n) memcpy(ctx->error,message.data,n); ctx->error[n]=0; return Y1_ERROR_ARGUMENT;
}
Y1Status y1_chr(Y1Context *ctx,Y1Int value,uint32_t *out) {
    if(value.negative||!y1_int_fits(value,21,false)) return y1_rt_error(ctx,Y1_ERROR_RANGE,"invalid Unicode scalar");
    uint32_t ch=value.words[0];
    if(ch>0x10ffff||(ch>=0xd800&&ch<=0xdfff)) return y1_rt_error(ctx,Y1_ERROR_RANGE,"invalid Unicode scalar");
    *out=ch; return Y1_OK;
}
Y1Status y1_ord_char(Y1Context *ctx,uint32_t value,uint32_t *out) {
    if(value==0x110000) return y1_rt_error(ctx,Y1_ERROR_RANGE,"empty character has no ordinal");
    if(value>0x10ffff||(value>=0xd800&&value<=0xdfff)) return y1_rt_error(ctx,Y1_ERROR_RANGE,"invalid Unicode scalar");
    *out=value; return Y1_OK;
}
Y1Status y1_ord_str(Y1Context *ctx,Y1String text,uint32_t *out) {
    if(!text.size) return y1_rt_error(ctx,Y1_ERROR_RANGE,"ord requires nonempty string");
    size_t at=0; return y1_utf8_decode(ctx,text,&at,out);
}
