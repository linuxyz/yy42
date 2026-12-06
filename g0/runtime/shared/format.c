#include "internal.h"
#include <string.h>
#include <stdio.h>
#include <math.h>
typedef struct { int kind; int64_t integer; double real; Y1String text; uint32_t character; } Argument;
static Y1Status format(Y1Context *ctx,Y1String fmt,Argument value,Y1String *result) {
    Y1Status status=y1_rt_validate(ctx,fmt); if(status) return status;
    if(fmt.size>SIZE_MAX-200010) return y1_rt_error(ctx,Y1_ERROR_MEMORY,"allocation overflow");
    char *out=y1_alloc(ctx,fmt.size+200010); if(!out) return Y1_ERROR_MEMORY;
    size_t z=0; bool used=false;
#define FAIL(message) do {status=y1_rt_error(ctx,Y1_ERROR_ARGUMENT,message); goto done;} while(0)
    for(size_t i=0;i<fmt.size;++i) {
        if(fmt.data[i]!='%') {out[z++]=fmt.data[i]; continue;}
        if(++i==fmt.size) FAIL("incomplete format");
        if(fmt.data[i]=='%') {out[z++]='%'; continue;}
        if(used) FAIL("sprintf expects exactly one conversion");
        used=true;
        size_t start=i;
        if(fmt.data[i]=='-'||fmt.data[i]=='+') ++i;
        uint32_t width=0,precision=0;
        while(i<fmt.size&&fmt.data[i]>='0'&&fmt.data[i]<='9') {
            width=width*10+(unsigned)(fmt.data[i++]-'0'); if(width>100000) FAIL("format width too large");
        }
        if(i<fmt.size&&fmt.data[i]=='.') {
            ++i; size_t digits=i;
            while(i<fmt.size&&fmt.data[i]>='0'&&fmt.data[i]<='9') {
                precision=precision*10+(unsigned)(fmt.data[i++]-'0'); if(precision>100000) FAIL("format precision too large");
            }
            if(i==digits) FAIL("invalid format");
        }
        if(i==fmt.size||i-start>20) FAIL("invalid format");
        char spec=fmt.data[i],pattern[32]="%"; size_t n=i-start+1;
        memcpy(pattern+1,fmt.data+start,i-start); int count=-1;
        if(value.kind==0&&spec&&strchr("dixoX",spec)) {
            pattern[n++]='l'; pattern[n++]='l'; pattern[n++]=spec; pattern[n]=0;
            count=(spec=='d'||spec=='i')?snprintf(out+z,200001,pattern,(long long)value.integer):
                snprintf(out+z,200001,pattern,(unsigned long long)value.integer);
        } else if(value.kind==1&&spec&&strchr("feg",spec)) {
            if(!isfinite(value.real)) FAIL("non-finite numeric argument");
            pattern[n++]=spec; pattern[n]=0; count=snprintf(out+z,200001,pattern,value.real);
        } else if(value.kind==2&&spec=='s') {
            if(value.text.size&&memchr(value.text.data,0,value.text.size)) FAIL("NUL in formatted string");
            Y1String copy; status=y1_rt_copy(ctx,value.text,&copy); if(status) goto done;
            pattern[n++]='s'; pattern[n]=0; count=snprintf(out+z,200001,pattern,copy.data); y1_free(ctx,(void *)copy.data);
        } else if(value.kind==3&&spec=='c') {
            Y1String text; status=y1_utf8_encode(ctx,&value.character,1,&text); if(status) goto done;
            memcpy(out+z,text.data,text.size); count=(int)text.size; y1_free(ctx,(void *)text.data);
        } else FAIL("format type mismatch");
        if(count<0||count>200000) FAIL("format output too large");
        z+=(size_t)count;
    }
    status=y1_rt_validate(ctx,(Y1String){out,z}); if(status) goto done;
    out[z]=0; *result=(Y1String){out,z}; return Y1_OK;
done:
    y1_free(ctx,out); return status;
#undef FAIL
}
Y1Status y1_sprintf_i64(Y1Context *ctx,Y1String fmt,int64_t value,Y1String *out) {return format(ctx,fmt,(Argument){.kind=0,.integer=value},out);}
Y1Status y1_sprintf_f64(Y1Context *ctx,Y1String fmt,double value,Y1String *out) {return format(ctx,fmt,(Argument){.kind=1,.real=value},out);}
Y1Status y1_sprintf_str(Y1Context *ctx,Y1String fmt,Y1String value,Y1String *out) {
    Y1Status status=y1_rt_validate(ctx,value); return status?status:format(ctx,fmt,(Argument){.kind=2,.text=value},out);
}
Y1Status y1_sprintf_char(Y1Context *ctx,Y1String fmt,uint32_t value,Y1String *out) {return format(ctx,fmt,(Argument){.kind=3,.character=value},out);}
