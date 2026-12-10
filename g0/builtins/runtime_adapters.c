#include "builtins.h"
#include "y1_std.h"
#include <string.h>
#include <limits.h>

static Y1String text_arg(YBuiltinContext *c, size_t i) {
    YText t = y_arg_text(c,i); return (Y1String){t.data,t.size};
}
static void text_result(YBuiltinContext *c, Y1String text) {
    YValue out = {0}; out.type = y_type(c->y,"str");
    out.text = (YText){(char *)text.data,text.size}; y_result(c,out);
}
static Y1File *file_arg(YBuiltinContext *c, bool allow_closed) {
    YAggregate *a=c->arguments[0].aggregate;
    if(!a||!a->native_kind||strcmp(a->native_kind,"file")||(!allow_closed&&a->closed))
        y_fail(c->y,c->loc,"invalid or closed file handle");
    return a->native;
}
#define CHECK(call) y_runtime_check(c->y,(call),c->loc)
#define START(id) void y_adapter_##id(YBuiltinContext *c) { Y1Context *rt=y_runtime(c->y);
#define END }
#define RT_MATH1(id,symbol) START(id) double out; CHECK(symbol(rt,y_arg_number(c,0),&out)); y_result_f64(c,out); END
#define RT_MATH2(id,symbol) START(id) double out; CHECK(symbol(rt,y_arg_number(c,0),y_arg_number(c,1),&out)); y_result_f64(c,out); END
#define RT_RAND0(id,symbol) START(id) double out; CHECK(symbol(rt,1,&out)); y_result_f64(c,out); END
#define RT_RAND1(id,symbol) START(id) double out; CHECK(symbol(rt,y_arg_number(c,0),&out)); y_result_f64(c,out); END
#define RT_SEED(id,symbol) START(id) symbol(rt,y_arg_u64(c,0)); END
#define RT_IABS(id,symbol) START(id) YValue out=c->arguments[0]; CHECK(symbol(rt,out.integer,out.type->bits,out.type->sign,&out.integer)); y_result(c,out); END
#define RT_FABS(id,symbol) START(id) YValue out=c->arguments[0]; CHECK(symbol(rt,out.real,&out.real)); y_result(c,out); END
#define RT_ICAST(id,symbol) START(id) int64_t out; CHECK(symbol(rt,c->arguments[0].integer,&out)); y_result_i64(c,out); END
#define RT_FCAST(id,symbol) START(id) int64_t out; CHECK(symbol(rt,y_arg_number(c,0),&out)); y_result_i64(c,out); END
#define RT_PINT(id,symbol) START(id) int64_t out; CHECK(symbol(rt,text_arg(c,0),&out)); y_result_i64(c,out); END
#define RT_PUINT(id,symbol) START(id) uint64_t out; CHECK(symbol(rt,text_arg(c,0),&out)); y_result_u64(c,out); END
#define RT_LENGTH(id,symbol) START(id) int32_t out; CHECK(symbol(rt,text_arg(c,0),&out)); y_result_i32(c,out); END
#define RT_STR1(id,symbol) START(id) Y1String out; CHECK(symbol(rt,text_arg(c,0),&out)); text_result(c,out); END
#define SUBSTR(id,symbol,count,has) START(id) Y1String out; CHECK(symbol(rt,text_arg(c,0),y_arg_i64(c,1),count,has,&out)); text_result(c,out); END
#define RT_SUBSTR2(id,symbol) SUBSTR(id,symbol,0,false)
#define RT_SUBSTR3(id,symbol) SUBSTR(id,symbol,y_arg_i64(c,2),true)
#define FIND(id,symbol,start) START(id) int32_t out; CHECK(symbol(rt,text_arg(c,0),text_arg(c,1),start,&out)); y_result_i32(c,out); END
#define RT_FIND2(id,symbol) FIND(id,symbol,(symbol == y1_str_rindex ? INT64_MAX : 0))
#define RT_FIND3(id,symbol) FIND(id,symbol,y_arg_i64(c,2))
#define RT_CHOP(id,symbol) START(id) Y1String out; uint32_t removed; CHECK(symbol(rt,text_arg(c,0),&out,&removed)); \
    YValue updated=c->arguments[0]; updated.text=(YText){(char *)out.data,out.size}; y_assign(c,0,updated); \
    YValue result={0}; result.type=y_type(c->y,"char"); result.character=removed; y_result(c,result); END
#define RT_CHOMP(id,symbol) START(id) Y1String out; int32_t removed; CHECK(symbol(rt,text_arg(c,0),&out,&removed)); \
    YValue updated=c->arguments[0]; updated.text=(YText){(char *)out.data,out.size}; y_assign(c,0,updated); y_result_i32(c,removed); END
#define RT_JOIN(id,symbol) START(id) YAggregate *a=c->arguments[1].aggregate; \
    if(a->size>SIZE_MAX/sizeof(Y1String)) y_fail(c->y,c->loc,"allocation overflow"); \
    Y1String *pieces=y_alloc(c->y,a->size*sizeof(*pieces)); \
    for(size_t i=0;i<a->size;++i) {YText t=y_item_value(a,i).text; pieces[i]=(Y1String){t.data,t.size};} \
    Y1String out; Y1Status status=symbol(rt,text_arg(c,0),pieces,a->size,&out); y1_free(rt,pieces); CHECK(status); text_result(c,out); END
#define RT_OPEN(id,symbol) START(id) Y1File *file; CHECK(symbol(rt,text_arg(c,0),text_arg(c,1),&file)); \
    YValue out=y_default(c->y,y_type(c->y,"class")); if(file) { \
        out.aggregate=y_alloc(c->y,sizeof(*out.aggregate)); out.aggregate->native=file; \
        out.aggregate->native_kind="file"; out.aggregate->type=out.type; y_push(c->y,&c->y->objects,out.aggregate); \
    } y_result(c,out); END
#define RT_CLOSE(id,symbol) START(id) bool out; CHECK(symbol(rt,file_arg(c,true),&out)); \
    c->arguments[0].aggregate->closed=true; y_result_bool(c,out); END
#define RT_READ(id,symbol) START(id) int64_t count=y_arg_i64(c,1); if(count<0) y_fail(c->y,c->loc,"negative read count"); \
    unsigned char *data=y_alloc(c->y,(size_t)count+1); size_t n; CHECK(symbol(rt,file_arg(c,false),data,(size_t)count,&n)); \
    YType *type=c->function->results.data[0]; YValue out=y_default(c->y,type); \
    for(size_t i=0;i<n;++i) {YValue b={0}; b.type=type->element; b.integer=y_int(data[i]); y_append(c->y,out.aggregate,b);} \
    y1_free(rt,data); y_result(c,out); END
#define RT_WRITE(id,symbol) START(id) YAggregate *a=c->arguments[1].aggregate; \
    if(a->size>INT32_MAX) y_fail(c->y,c->loc,"file write count overflow"); \
    unsigned char *data=y_alloc(c->y,a->size); for(size_t i=0;i<a->size;++i) data[i]=(unsigned char)y_item_value(a,i).integer.words[0]; \
    size_t n; Y1Status status=symbol(rt,file_arg(c,false),data,a->size,&n); y1_free(rt,data); CHECK(status); y_result_i32(c,(int32_t)n); END
#define RT_PRINT(id,symbol) START(id) Y1String text=text_arg(c,1); size_t n; CHECK(symbol(rt,file_arg(c,false),text.data,text.size,&n)); END
#define LINE(id,symbol,one) START(id) Y1String out; bool more; CHECK(symbol(rt,file_arg(c,false),one,&out,&more)); text_result(c,out); y_result_bool(c,more); END
#define RT_LINE(id,symbol) LINE(id,symbol,false)
#define RT_SCALAR(id,symbol) LINE(id,symbol,true)
#define RT_SEEK(id,symbol) START(id) bool out; CHECK(symbol(rt,file_arg(c,false),y_arg_i64(c,1),(int32_t)y_arg_i64(c,2),&out)); y_result_bool(c,out); END
#define RT_TELL(id,symbol) START(id) int64_t out; CHECK(symbol(rt,file_arg(c,false),&out)); y_result_i64(c,out); END
#define RT_FILENO(id,symbol) START(id) int32_t out; CHECK(symbol(rt,file_arg(c,false),&out)); y_result_i32(c,out); END
#define RT_FILEBOOL(id,symbol) START(id) bool out; CHECK(symbol(rt,file_arg(c,false),&out)); y_result_bool(c,out); END
static void *resource_arg(YBuiltinContext *c,size_t index,const char *kind,bool allow_closed) {
    YAggregate *a=c->arguments[index].aggregate;
    if(!a||!a->native_kind||strcmp(a->native_kind,kind)||(!allow_closed&&a->closed)) y_fail(c->y,c->loc,"invalid or closed %s handle",kind);
    return a->native;
}
static YValue resource_value(YBuiltinContext *c,void *pointer,const char *kind) {
    YValue out=y_default(c->y,y_type(c->y,"class"));
    if(pointer) {out.aggregate=y_alloc(c->y,sizeof(*out.aggregate)); out.aggregate->native=pointer; out.aggregate->native_kind=kind; out.aggregate->type=out.type; y_push(c->y,&c->y->objects,out.aggregate);}
    return out;
}
static Y1Strings strings_arg(YBuiltinContext *c,size_t index) {
    YAggregate *a=c->arguments[index].aggregate; if(a->size>SIZE_MAX/sizeof(Y1String)) y_fail(c->y,c->loc,"allocation overflow");
    Y1String *data=y_alloc(c->y,a->size*sizeof(*data));
    for(size_t i=0;i<a->size;++i) {YText t=y_item_value(a,i).text; data[i]=(Y1String){t.data,t.size};} return (Y1Strings){data,a->size};
}
static Y1Bytes bytes_arg(YBuiltinContext *c,size_t index) {
    YAggregate *a=c->arguments[index].aggregate; unsigned char *data=y_alloc(c->y,a->size);
    for(size_t i=0;i<a->size;++i) data[i]=(unsigned char)y_item_value(a,i).integer.words[0]; return (Y1Bytes){data,a->size};
}
static void strings_result(YBuiltinContext *c,Y1Strings strings,bool owned) {
    YValue out=y_default(c->y,c->function->results.data[0]);
    for(size_t i=0;i<strings.size;++i) {YValue value=y_default(c->y,y_type(c->y,"str"));
        value.text=(YText){owned?(char *)strings.data[i].data:y_string(c->y,strings.data[i].data,strings.data[i].size),strings.data[i].size}; y_append(c->y,out.aggregate,value);}
    if(owned) y1_free(y_runtime(c->y),(void *)strings.data); y_result(c,out);
}
static void bytes_result(YBuiltinContext *c,Y1Bytes data,size_t index) {
    YValue out=y_default(c->y,c->function->results.data[index]);
    for(size_t i=0;i<data.size;++i) {YValue b={0}; b.type=out.type->element; b.integer=y_int(data.data[i]); y_append(c->y,out.aggregate,b);}
    y1_free(y_runtime(c->y),(void *)data.data); y_result(c,out);
}
static void ordinal_result(YBuiltinContext *c,uint32_t number,bool character) {
    YValue out={0}; out.type=y_type(c->y,character?"char":"u32"); out.character=number; out.integer=y_int(number); y_result(c,out);
}
static Y1Sockets sockets_arg(YBuiltinContext *c,size_t index) {
    YAggregate *a=c->arguments[index].aggregate; if(a->size>SIZE_MAX/sizeof(Y1Socket *)) y_fail(c->y,c->loc,"allocation overflow");
    Y1Socket **data=y_alloc(c->y,a->size*sizeof(*data));
    for(size_t i=0;i<a->size;++i) {YAggregate *item=y_item_value(a,i).aggregate;
        if(!item||!item->native_kind||strcmp(item->native_kind,"socket")||item->closed) y_fail(c->y,c->loc,"invalid or closed socket handle"); data[i]=item->native;}
    return (Y1Sockets){data,a->size};
}
static void sockets_result(YBuiltinContext *c,Y1Sockets ready,size_t index) {
    YAggregate *input=c->arguments[index].aggregate; YValue out=y_default(c->y,c->function->results.data[index]);
    for(size_t i=0;i<ready.size;++i) for(size_t j=0;j<input->size;++j) if(y_item_value(input,j).aggregate->native==ready.data[i]) {y_append(c->y,out.aggregate,y_item_value(input,j));break;}
    y1_free(y_runtime(c->y),(void *)ready.data); y_result(c,out);
}
static void process_result(YBuiltinContext *c,Y1ProcessResult result,bool binary) {
    y_result_i32(c,result.code);
    if(binary) {bytes_result(c,result.output,1);bytes_result(c,result.error,2);}
    else {text_result(c,(Y1String){(const char *)result.output.data,result.output.size});text_result(c,(Y1String){(const char *)result.error.data,result.error.size});}
}

#define RT_INPUT(id,symbol) START(id) Y1String out; bool more; CHECK(symbol(rt,&out,&more)); text_result(c,out); y_result_bool(c,more); END
#define RT_OUTPUT(id,symbol) START(id) CHECK(symbol(rt,text_arg(c,0))); END
#define RT_OUTPUT_I(id,symbol) START(id) CHECK(symbol(rt,(int32_t)y_arg_i64(c,0))); END
#define RT_ASSERT0(id,symbol) START(id) CHECK(symbol(rt,c->arguments[0].boolean,(Y1String){"assertion failed",16})); END
#define RT_ASSERT1(id,symbol) START(id) CHECK(symbol(rt,c->arguments[0].boolean,text_arg(c,1))); END
#define RT_CHR(id,symbol) START(id) uint32_t out; CHECK(symbol(rt,c->arguments[0].integer,&out)); ordinal_result(c,out,true); END
#define RT_ORDCHAR(id,symbol) START(id) uint32_t out; CHECK(symbol(rt,c->arguments[0].character,&out)); ordinal_result(c,out,false); END
#define RT_ORDSTR(id,symbol) START(id) uint32_t out; CHECK(symbol(rt,text_arg(c,0),&out)); ordinal_result(c,out,false); END
#define FORMAT(id,symbol,value) START(id) Y1String out; CHECK(symbol(rt,text_arg(c,0),value,&out)); text_result(c,out); END
#define RT_FMT_I(id,symbol) FORMAT(id,symbol,y_arg_i64(c,1))
#define RT_FMT_F(id,symbol) FORMAT(id,symbol,y_arg_number(c,1))
#define RT_FMT_S(id,symbol) FORMAT(id,symbol,text_arg(c,1))
#define RT_FMT_C(id,symbol) FORMAT(id,symbol,c->arguments[1].character)
#define RT_FS_STR(id,symbol) RT_STR1(id,symbol)
#define RT_FS_STR2(id,symbol) START(id) Y1String out; CHECK(symbol(rt,text_arg(c,0),text_arg(c,1),&out)); text_result(c,out); END
#define RT_FS_BOOL(id,symbol) START(id) bool out; CHECK(symbol(rt,text_arg(c,0),&out)); y_result_bool(c,out); END
#define RT_FS_BOOL2(id,symbol) START(id) bool out; CHECK(symbol(rt,text_arg(c,0),text_arg(c,1),&out)); y_result_bool(c,out); END
#define RT_FS_MODE(id,symbol) START(id) bool out; CHECK(symbol(rt,text_arg(c,0),(int32_t)y_arg_i64(c,1),&out)); y_result_bool(c,out); END
#define RT_FS_SIZE(id,symbol) START(id) bool out; CHECK(symbol(rt,text_arg(c,0),y_arg_i64(c,1),&out)); y_result_bool(c,out); END
#define RT_FS_STAT(id,symbol) START(id) Y1Stat out; CHECK(symbol(rt,text_arg(c,0),&out)); y_result_bool(c,out.exists); y_result_i64(c,out.size); y_result_bool(c,out.file); y_result_bool(c,out.directory); END
#define RT_CWD(id,symbol) START(id) Y1String out; CHECK(symbol(rt,&out)); text_result(c,out); END
#define RT_GLOB(id,symbol) START(id) Y1Strings out; CHECK(symbol(rt,text_arg(c,0),&out)); strings_result(c,out,true); END
#define RT_DIR_OPEN(id,symbol) START(id) Y1Directory *out; CHECK(symbol(rt,text_arg(c,0),&out)); y_result(c,resource_value(c,out,"directory")); END
#define RESOURCE_CLOSE(id,symbol,kind) START(id) bool out; CHECK(symbol(rt,resource_arg(c,0,kind,true),&out)); c->arguments[0].aggregate->closed=true; y_result_bool(c,out); END
#define RT_DIR_CLOSE(id,symbol) RESOURCE_CLOSE(id,symbol,"directory")
#define RT_DIR_READ(id,symbol) START(id) Y1String out; bool more; CHECK(symbol(rt,resource_arg(c,0,"directory",false),&out,&more)); text_result(c,out); y_result_bool(c,more); END
#define RT_DIR_REWIND(id,symbol) START(id) CHECK(symbol(rt,resource_arg(c,0,"directory",false))); END
#define RT_DIR_SEEK(id,symbol) START(id) CHECK(symbol(rt,resource_arg(c,0,"directory",false),(int32_t)y_arg_i64(c,1))); END
#define RT_DIR_TELL(id,symbol) START(id) int32_t out; CHECK(symbol(rt,resource_arg(c,0,"directory",false),&out)); y_result_i32(c,out); END
#define RT_ARGS(id,symbol) START(id) Y1Strings out; CHECK(symbol(rt,&out)); strings_result(c,out,false); END
#define RT_TERMINAL(id,symbol) START(id) bool out; CHECK(symbol(rt,(int32_t)y_arg_i64(c,0),&out)); y_result_bool(c,out); END
#define RT_PID(id,symbol) START(id) uint64_t out; CHECK(symbol(rt,&out)); y_result_u64(c,out); END
#define RT_ENV(id,symbol) START(id) Y1String out; bool present; CHECK(symbol(rt,text_arg(c,0),&out,&present)); text_result(c,out); y_result_bool(c,present); END
#define RUN_TEXT(id,symbol,input,dir) START(id) Y1Strings args=strings_arg(c,0); Y1ProcessResult out; Y1Status status=symbol(rt,args,input,dir,&out); y1_free(rt,(void *)args.data); CHECK(status); process_result(c,out,false); END
#define RT_RUN0(id,symbol) RUN_TEXT(id,symbol,((Y1String){"",0}),((Y1String){"",0}))
#define RT_RUN1(id,symbol) RUN_TEXT(id,symbol,text_arg(c,1),((Y1String){"",0}))
#define RT_RUN2(id,symbol) RUN_TEXT(id,symbol,text_arg(c,1),text_arg(c,2))
#define RUN_BYTES(id,symbol,dir) START(id) Y1Strings args=strings_arg(c,0); Y1Bytes input=bytes_arg(c,1); Y1ProcessResult out; Y1Status status=symbol(rt,args,input,dir,&out); y1_free(rt,(void *)args.data); y1_free(rt,(void *)input.data); CHECK(status); process_result(c,out,true); END
#define RT_RUN_BYTES1(id,symbol) RUN_BYTES(id,symbol,((Y1String){"",0}))
#define RT_RUN_BYTES2(id,symbol) RUN_BYTES(id,symbol,text_arg(c,2))
#define RT_PROCESS_START(id,symbol) START(id) Y1Strings args=strings_arg(c,0); Y1Child *child; \
    Y1Status status=symbol(rt,args,text_arg(c,1),text_arg(c,2),&child); \
    y1_free(rt,(void *)args.data); CHECK(status); y_result(c,resource_value(c,child,"process")); END
#define RT_PROCESS_WAIT(id,symbol) START(id) YAggregate *array=c->arguments[0].aggregate; \
    Y1Child *children[64]; \
    if(array->size>sizeof(children)/sizeof(*children)) y_fail(c->y,c->loc,"process wait requires 1 to 64 handles"); \
    for(size_t i=0;i<array->size;++i) { \
        YAggregate *child=y_item_value(array,i).aggregate; \
        if(!child||!child->native_kind||strcmp(child->native_kind,"process")) y_fail(c->y,c->loc,"invalid process handle"); \
        children[i]=child->native; \
    } \
    int32_t selected,code; CHECK(symbol(rt,children,array->size,&selected,&code)); \
    y_result_i32(c,selected); y_result_i32(c,code); END
#define SOCKET_ARG resource_arg(c,0,"socket",false)
#define RT_SOCK_OPEN(id,symbol) START(id) Y1Socket *out; CHECK(symbol(rt,text_arg(c,0),text_arg(c,1),&out)); y_result(c,resource_value(c,out,"socket")); END
#define RT_SOCK_PAIR(id,symbol) START(id) Y1Socket *a,*b; CHECK(symbol(rt,&a,&b)); y_result(c,resource_value(c,a,"socket")); y_result(c,resource_value(c,b,"socket")); END
#define RT_SOCK_CLOSE(id,symbol) RESOURCE_CLOSE(id,symbol,"socket")
#define RT_SOCK_ADDR(id,symbol) START(id) bool out; CHECK(symbol(rt,SOCKET_ARG,text_arg(c,1),(int32_t)y_arg_i64(c,2),&out)); y_result_bool(c,out); END
#define RT_SOCK_INT(id,symbol) START(id) bool out; CHECK(symbol(rt,SOCKET_ARG,(int32_t)y_arg_i64(c,1),&out)); y_result_bool(c,out); END
#define RT_SOCK_ACCEPT(id,symbol) START(id) Y1Socket *out; CHECK(symbol(rt,SOCKET_ARG,&out)); y_result(c,resource_value(c,out,"socket")); END
#define SEND(id,symbol,flags) START(id) Y1Bytes input=bytes_arg(c,1); int32_t out; Y1Status status=symbol(rt,SOCKET_ARG,input,flags,&out); y1_free(rt,(void *)input.data); CHECK(status); y_result_i32(c,out); END
#define RT_SEND0(id,symbol) SEND(id,symbol,0)
#define RT_SEND1(id,symbol) SEND(id,symbol,(int32_t)y_arg_i64(c,2))
#define RECV(id,symbol,flags) START(id) Y1Bytes out; CHECK(symbol(rt,SOCKET_ARG,(int32_t)y_arg_i64(c,1),flags,&out)); bytes_result(c,out,0); END
#define RT_RECV0(id,symbol) RECV(id,symbol,0)
#define RT_RECV1(id,symbol) RECV(id,symbol,(int32_t)y_arg_i64(c,2))
#define RT_SOCK_NAME(id,symbol) START(id) Y1String host; int32_t port; CHECK(symbol(rt,SOCKET_ARG,&host,&port)); text_result(c,host); y_result_i32(c,port); END
#define RT_SOCK_SET(id,symbol) START(id) bool out; CHECK(symbol(rt,SOCKET_ARG,text_arg(c,1),(int32_t)y_arg_i64(c,2),&out)); y_result_bool(c,out); END
#define RT_SOCK_GET(id,symbol) START(id) int32_t out; CHECK(symbol(rt,SOCKET_ARG,text_arg(c,1),&out)); y_result_i32(c,out); END
#define RT_SOCK_SELECT(id,symbol) START(id) Y1Sockets readers=sockets_arg(c,0),writers=sockets_arg(c,1),a,b; Y1Status status=symbol(rt,readers,writers,(int32_t)y_arg_i64(c,2),&a,&b); y1_free(rt,(void *)readers.data); y1_free(rt,(void *)writers.data); CHECK(status); sockets_result(c,a,0); sockets_result(c,b,1); END

#define Y_BUILTIN(id,module,signature,handler,effects)
#define Y_RUNTIME(id,module,signature,kind,symbol,effects) RT_##kind(id,symbol)
#include "table.def"
#undef Y_RUNTIME
#undef Y_BUILTIN
