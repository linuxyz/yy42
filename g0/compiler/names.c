#include "compiler.h"
#include "platform.h"
#include <stdarg.h>

static char *format(Y*y,const char*f,...){
    va_list a,b;va_start(a,f);va_copy(b,a);int n=vsnprintf(NULL,0,f,b);va_end(b);
    if(n<0)y_fail(y,(YLoc){0},"cannot format C symbol");char*s=y_alloc(y,(size_t)n+1);vsnprintf(s,(size_t)n+1,f,a);va_end(a);return s;
}
char *y_c_escape(Y*y,const char*s){
    static const char hex[]="0123456789ABCDEF";size_t n=strlen(s);char*out=y_alloc(y,n*3+1),*p=out;
    for(size_t i=0;i<n;++i){unsigned char c=(unsigned char)s[i];
        if((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9'))*p++=(char)c;
        else {*p++='_';*p++=hex[c>>4];*p++=hex[c&15];}}
    *p=0;return out;
}
static char *slashes(Y*y,const char*s){char*out=y_string(y,s,strlen(s));for(char*p=out;*p;++p)if(*p=='\\')*p='/';return out;}
char *y_c_relative(Y*y,const char*directory,const char*file){
    const char*a=slashes(y,directory),*b=slashes(y,file);size_t common=0;
    for(size_t i=0;a[i]&&b[i]&&a[i]==b[i];++i)if(a[i]=='/')common=i+1;
    if(!strncmp(a,b,strlen(a))&&b[strlen(a)]=='/')common=strlen(a)+1;
    size_t up=0;for(const char*p=a+((common>strlen(a))?strlen(a):common);*p;++p)if(*p=='/')++up;
    if(common<=strlen(a)&&a[common])++up;
    char*out=y_alloc(y,up*3+strlen(b+common)+1),*p=out;for(size_t i=0;i<up;++i){memcpy(p,"../",3);p+=3;}strcpy(p,b+common);return out;
}
static YCModule *file_module(YCOutput*out,const char*file){
    if(!file)return NULL;for(size_t i=0;i<out->modules.size;++i){YCModule*m=out->modules.data[i];if(!strcmp(m->file,file))return m;}return NULL;
}
const char *y_c_record_name(Y *y, YType *type) {
    const char *name = NULL;
    for (YType *record = type; record; record = record->scope->parent->owner) {
        YEnv *parent = record->scope->parent;
        const char *part = record->name;
        if (part[0] == '_') {
            for (size_t i = 0; i < parent->bindings.size; ++i) {
                YBinding *binding = parent->bindings.data[i];
                if (binding->is_type && binding->type == record && binding->name[0] != '_') {
                    part = binding->name;
                    break;
                }
            }
        }
        name = name ? format(y, "%s.%s", part, name) : part;
    }
    return name;
}
static YLoc definition_loc(YNode*n,YType*t,int depth){
    if(!n||depth>512)return (YLoc){0};
    if((n->kind==YN_TYPE||n->kind==YN_VARIABLE||n->kind==YN_NEW||n->kind==YN_RECORD)&&(n->type==t||n->syntax==t))return n->token.loc;
    YNode*children[]={n->a,n->b,n->c,n->first,n->second,n->third};
    for(size_t i=0;i<sizeof(children)/sizeof(*children);++i){YLoc l=definition_loc(children[i],t,depth+1);if(l.file)return l;}
    YVec vectors[]={n->body,n->left,n->right,n->arms};for(size_t i=0;i<sizeof(vectors)/sizeof(*vectors);++i)for(size_t j=0;j<vectors[i].size;++j){YLoc l=definition_loc(vectors[i].data[j],t,depth+1);if(l.file)return l;}
    if(n->kind==YN_FUNCTION&&n->function){YFunction*f=n->function;for(size_t i=0;i<f->params.size;++i){YParam*p=f->params.data[i];if(p->type==t)return p->loc;}return definition_loc(f->body,t,depth+1);}
    return (YLoc){0};
}
static char *type_id(Y*y,YCOutput*out,YType*t,int depth){
    if(!t)return "void";if(depth>128)y_fail(y,(YLoc){0},"C signature nesting too deep");
    switch(t->kind){
    case Y_INT:return format(y,"%c%d",t->sign?'i':'u',t->bits);
    case Y_FLOAT:return format(y,"f%d",t->bits);
    case Y_BOOL:return "bool";case Y_CHAR:return "char";case Y_STR:return "str";case Y_VOID:return "void";
    case Y_NIL:return "nil";case Y_RESOURCE:return "resource";case Y_MODULE:return "module";
    case Y_ARRAY:{char*s=format(y,"array(%s",type_id(y,out,t->element,depth+1));for(size_t i=0;i<t->rank;++i)s=format(y,"%s,%lld",s,(long long)(t->shape?t->shape[i]:-2));return format(y,"%s)",s);}
    case Y_FUNCTION:{char*s="fn(";for(size_t i=0;i<t->params.size;++i)s=format(y,"%s%s%s;",s,t->readonly&&t->readonly[i]?"const ":"",type_id(y,out,t->params.data[i],depth+1));s=format(y,"%s)->(",s);for(size_t i=0;i<t->results.size;++i)s=format(y,"%s%s;",s,type_id(y,out,t->results.data[i],depth+1));return format(y,"%s)",s);}
    case Y_STRUCT:case Y_CLASS:{
        YCModule*m=file_module(out,t->scope?t->scope->file:NULL);
        if (m && t->name && t->scope->parent)
            return format(y, "%s(%s:%s)", t->kind == Y_CLASS ? "class" : "struct", m->logical,
                          y_c_record_name(y, t));
        if(m)for(size_t i=0;i<m->scope->bindings.size;++i){YBinding*b=m->scope->bindings.data[i];if(b->is_type&&b->type==t)return format(y,"%s(%s:%s)",t->kind==Y_CLASS?"class":"struct",m->logical,b->name);}
        /* Anonymous types are nominal; use their defining source position. */
        YLoc loc={0};if(t->fields.size)loc=((YParam*)t->fields.data[0])->loc;
        if(!loc.file)for(size_t i=0;i<out->modules.size;++i){loc=definition_loc(((YCModule*)out->modules.data[i])->root,t,0);if(loc.file)break;}
        if(!loc.file)return format(y,"runtime(%s:%s)",t->kind==Y_CLASS?"class":"struct",t->name?t->name:"");
        YCModule*origin=file_module(out,loc.file);return format(y,"anonymous(%s:%d:%d)",origin?origin->logical:"runtime",loc.line,loc.column);
    }}y_fail(y,(YLoc){0},"unsupported type in C signature");
}
const char *y_c_type_signature(Y *y, YCOutput *output, YType *type) {
    return type_id(y, output, type, 0);
}
const char *y_c_function_signature(Y *y, YCOutput *output, YFunction *function) {
    char *signature = "fn(";
    for (size_t i = 0; i < function->params.size; ++i) {
        YParam *parameter = function->params.data[i];
        signature = format(y, "%s%s%s;", signature, parameter->readonly ? "const " : "",
                           y_c_type_signature(y, output, parameter->type));
    }
    signature = format(y, "%s)->%s%s(", signature, function->result_readonly ? "const " : "",
                       function->returns_position ? "&" : "");
    for (size_t i = 0; i < function->results.size; ++i)
        signature = format(y, "%s%s;", signature, y_c_type_signature(y, output, function->results.data[i]));
    return format(y, "%s)", signature);
}
static void export_one(Y*y,YCModule*m,int kind,const char*name,const char*signature,void*definition){
    YCExport*e=y_alloc(y,sizeof(*e));e->kind=kind;e->name=name;e->signature=signature;e->definition=definition;
    const char*tag=kind==0?"f":kind==1?"v":"t";e->symbol=format(y,"%s__%s_%s",m->symbol,tag,y_c_escape(y,name));
    if(signature)e->symbol=format(y,"%s__s_%s",e->symbol,y_c_escape(y,signature));
    for(size_t i=0;i<m->exports.size;++i)if(!strcmp(((YCExport*)m->exports.data[i])->symbol,e->symbol))y_fail(y,(YLoc){m->file,1,1},"duplicate generated C symbol: %s",name);
    y_push(y,&m->exports,e);
}
void y_c_exports(Y*y,YCOutput*out){
    for(size_t i=0;i<out->modules.size;++i){YCModule*m=out->modules.data[i];
        for(size_t k=0;k<m->scope->bindings.size;++k){YBinding*b=m->scope->bindings.data[k];
            if(!b->name||b->name[0]=='_'||b->name[0]=='$'||(b->type&&b->type->kind==Y_MODULE))continue;
            if(b->functions.size){for(size_t j=0;j<b->functions.size;++j){YFunction*f=b->functions.data[j];if(f->owner||!y_function_exported(f))continue;
                export_one(y,m,0,b->name,y_c_function_signature(y,out,f),f);
            }}else export_one(y,m,b->is_type?2:1,b->name,NULL,b->is_type?(void*)b->type:(void*)b);
        }
    }
}
