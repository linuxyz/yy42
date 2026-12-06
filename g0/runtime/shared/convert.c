#include "internal.h"
#include <math.h>
#include <string.h>
#include <stdio.h>
Y1Status y1_int_abs(Y1Context *ctx,Y1Int value,int bits,bool sign,Y1Int *out) {
    value.negative=false;
    if(!y1_int_fits(value,bits,sign)) return y1_rt_error(ctx,Y1_ERROR_RANGE,"integer overflow");
    *out=value; return Y1_OK;
}
Y1Status y1_int_to_i64(Y1Context *ctx,Y1Int value,int64_t *out) {
    if(!y1_int_fits(value,64,true)) return y1_rt_error(ctx,Y1_ERROR_RANGE,"integer conversion overflow");
    uint64_t u=(uint64_t)value.words[0] + ((uint64_t)value.words[1]<<32);
    /* Express the negative minimum without an implementation-defined unsigned cast. */
    *out=value.negative && u ? -(int64_t)(u-1)-1 : (int64_t)u;
    return Y1_OK;
}
Y1Status y1_f64_to_i64(Y1Context *ctx,double value,int64_t *out) {
    Y1Int integer; Y1Status status=y1_int_from_real(ctx,value,&integer);
    return status ? status : y1_int_to_i64(ctx,integer,out);
}
Y1Status y1_math_abs(Y1Context *ctx,double value,double *out) {
    if(!isfinite(value)) return y1_rt_error(ctx,Y1_ERROR_RANGE,"non-finite numeric argument");
    *out=fabs(value); return Y1_OK;
}
static Y1Status parse(Y1Context *ctx,Y1String input,int base,bool sign,Y1Int *result) {
    const char *name=sign?"int":base==16?"hex":"oct";
    size_t at=0; bool negative=false;
    if(!sign) while(at<input.size && strchr(" \t\n\r",input.data[at]) && input.data[at]) ++at;
    if(sign && input.size && (input.data[0]=='+'||input.data[0]=='-')) negative=input.data[at++]=='-';
    if(!sign && input.size-at>1 && input.data[at]=='0' &&
       (input.data[at+1]=='x'||input.data[at+1]=='X'||
        (base==8 && strchr("bBoO",input.data[at+1]) && input.data[at+1]))) ++at;
    if(!sign && at<input.size) {
        char p=input.data[at];
        if(p=='x'||p=='X') {base=16; ++at;}
        else if(base==8 && (p=='b'||p=='B')) {base=2; ++at;}
        else if(base==8 && (p=='o'||p=='O')) ++at;
    }
    Y1Int out={0}; bool digit=false,separator=false;
    for(;at<input.size;++at) {
        char ch=input.data[at];
        if(ch=='_') {
            if(!digit||separator||at+1==input.size) return y1_rt_error(ctx,Y1_ERROR_ARGUMENT,"invalid digit separator");
            separator=true; continue;
        }
        int d=ch>='0'&&ch<='9'?ch-'0':ch>='a'&&ch<='f'?ch-'a'+10:ch>='A'&&ch<='F'?ch-'A'+10:-1;
        if(d<0||d>=base) {
            char message[80]; snprintf(message,sizeof(message),sign?"int requires a decimal integer string":"%s has invalid digit",name);
            return y1_rt_error(ctx,Y1_ERROR_ARGUMENT,message);
        }
        Y1Status status=y1_int_op(ctx,"*",out,y1_int(base),&out);
        if(status) return status;
        status=y1_int_op(ctx,"+",out,y1_int(d),&out); if(status) return status;
        digit=true; separator=false;
    }
    if(!digit) {
        char message[80]; snprintf(message,sizeof(message),"%s requires digits",name);
        return y1_rt_error(ctx,Y1_ERROR_ARGUMENT,message);
    }
    out.negative=negative&&!y1_int_zero(out); *result=out; return Y1_OK;
}
Y1Status y1_str_to_i64(Y1Context *ctx,Y1String text,int64_t *out) {
    Y1Int value; Y1Status status=parse(ctx,text,10,true,&value);
    return status ? status : y1_int_to_i64(ctx,value,out);
}
static Y1Status unsigned_parse(Y1Context *ctx,Y1String text,int base,uint64_t *out) {
    Y1Int value; Y1Status status=parse(ctx,text,base,false,&value);
    if(status) return status;
    if(!y1_int_fits(value,64,false)) return y1_rt_error(ctx,Y1_ERROR_RANGE,"integer parsing overflow");
    *out=(uint64_t)value.words[0]+((uint64_t)value.words[1]<<32); return Y1_OK;
}
Y1Status y1_hex(Y1Context *ctx,Y1String text,uint64_t *out) { return unsigned_parse(ctx,text,16,out); }
Y1Status y1_oct(Y1Context *ctx,Y1String text,uint64_t *out) { return unsigned_parse(ctx,text,8,out); }
