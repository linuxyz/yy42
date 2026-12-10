#include "compiler.h"
#include "platform.h"
#include <inttypes.h>
#include <stdarg.h>
#include "templates.inc"

enum { CN,CT,CE,CB,CF,CP,CM,CQ };
typedef struct {void *pointer;int kind;unsigned roles;size_t unit;} Object;
typedef struct {Y*y;Object *objects;size_t size,capacity;size_t *map,map_capacity;FILE*out;const YCOptions*options;YCOutput *output;} Graph;
/* Typed lowering is available at every C optimization level. */
static bool native_plan(YNode*n){
    YScalarPlan*p=n->scalar_plan;if(!p||p->failed||p->registers>2048||p->count>12000)return false;
    for(size_t i=0;i<p->count;++i)if(p->code[i].op==IR_LOCATE_SLOW)return false;
    return true;
}
static bool builtin_scope(Graph*g,YEnv*env){
    if(env==g->y->prelude)return true;
    for(size_t i=0;i<g->y->modules.size;++i){YModule*m=g->y->modules.data[i];if(m->scope==env&&!m->tree&&m->executed)return true;}
    return false;
}
static const char *ctypes[]={"YNode","YType","YEnv","YBinding","YFunction","YParam","YModule","YScalarPlan"};
static void print(Graph*g,const char*f,...){va_list a;va_start(a,f);vfprintf(g->out,f,a);va_end(a);}
static size_t hash(void*p){return ((uintptr_t)p>>4)*UINT64_C(11400714819323198485);}
static size_t lookup(Graph*g,void*p){if(!p)return SIZE_MAX;size_t at=hash(p)&(g->map_capacity-1);while(g->map[at]){size_t i=g->map[at]-1;if(g->objects[i].pointer==p)return i;at=(at+1)&(g->map_capacity-1);}return SIZE_MAX;}
static size_t object(Graph*,void*,int);
static void vector(Graph*g,YVec v,int kind){for(size_t i=0;i<v.size;++i)object(g,v.data[i],kind);}
static size_t object(Graph*g,void*p,int kind){
    if(!p)return SIZE_MAX;size_t old=lookup(g,p);if(old!=SIZE_MAX)return old;
    if((g->size+1)*2>=g->map_capacity){
        g->map_capacity=g->map_capacity?g->map_capacity*2:1024;g->map=y_alloc(g->y,g->map_capacity*sizeof(*g->map));
        for(size_t i=0;i<g->size;++i){size_t at=hash(g->objects[i].pointer)&(g->map_capacity-1);while(g->map[at])at=(at+1)&(g->map_capacity-1);g->map[at]=i+1;}
    }
    if(g->size==g->capacity){g->capacity=g->capacity?g->capacity*2:512;Object*o=y_alloc(g->y,g->capacity*sizeof(*o));if(g->size)memcpy(o,g->objects,g->size*sizeof(*o));g->objects=o;}
    size_t id=g->size++;g->objects[id]=(Object){p,kind,0,SIZE_MAX};size_t at=hash(p)&(g->map_capacity-1);while(g->map[at])at=(at+1)&(g->map_capacity-1);g->map[at]=id+1;
    switch(kind){
    case CN:{YNode*n=p;object(g,n->a,CN);object(g,n->b,CN);object(g,n->c,CN);object(g,n->first,CN);object(g,n->second,CN);object(g,n->third,CN);
        vector(g,n->body,CN);vector(g,n->left,CN);vector(g,n->right,CN);vector(g,n->arms,CN);
        if(n->kind==YN_INDEX)vector(g,n->labels,CN);
        object(g,n->type,CT);if(n->kind!=YN_SIZEOF)object(g,n->syntax,CT);object(g,n->function,CF);object(g,n->module,CE);object(g,n->binding,CB);
        if(n->kind==YN_LITERAL&&!n->literal_value){YValue literal=y_eval(g->y,n);n->literal_value=y_alloc(g->y,sizeof(*n->literal_value));*n->literal_value=literal;}
        if(native_plan(n))object(g,n->scalar_plan,CQ);break;}
    case CT:{YType*t=p;object(g,t->element,CT);vector(g,t->params,CT);vector(g,t->results,CT);vector(g,t->fields,CP);vector(g,t->methods,CF);object(g,t->scope,CE);object(g,t->destructor,CF);break;}
    case CE:{YEnv*e=p;object(g,e->parent,CE);object(g,e->owner,CT);if(!builtin_scope(g,e))vector(g,e->bindings,CB);break;}
    case CB:{YBinding*b=p;object(g,b->type,CT);vector(g,b->functions,CF);object(g,b->scope,CE);break;}
    case CF:{YFunction*f=p;vector(g,f->params,CP);vector(g,f->results,CT);object(g,f->body,CN);object(g,f->scope,CE);object(g,f->type,CT);object(g,f->owner,CT);break;}
    case CP:{YParam*a=p;object(g,a->type,CT);object(g,a->initial,CN);break;}
    case CM:{YModule*m=p;object(g,m->scope,CE);object(g,m->tree,CN);break;}
    case CQ:{YScalarPlan*plan=p;vector(g,plan->symbols,CB);for(size_t i=0;i<plan->count;++i)object(g,plan->code[i].site,CN);break;}
    }
    return id;
}
static void string(Graph*g,const char*s,size_t n){if(!s){print(g,"NULL");return;}print(g,"\"");for(size_t i=0;i<n;++i){unsigned char c=(unsigned char)s[i];if(c>=32&&c<127&&c!='"'&&c!='\\'&&c!='?')fputc(c,g->out);else print(g,"\\%03o",c);}print(g,"\"");}
static void text(Graph*g,const char*s){string(g,s,s?strlen(s):0);}
static void source_line(Graph *g, YLoc loc) {
    if (!loc.file || loc.line < 1) return;
    /* A #line filename is an unevaluated string in Clang. Use simple
       escapes and preserve UTF-8 instead of emitting octal escapes. */
    print(g,"#line %d \"",loc.line);
    for(const unsigned char *p=(const unsigned char*)loc.file;*p;++p){
        unsigned char ch=*p;
#ifdef _WIN32
        if(ch=='\\')ch='/';
#endif
        if(ch=='\n')fputs("\\n",g->out);
        else if(ch=='\r')fputs("\\r",g->out);
        else {
            if(ch=='\\'||ch=='"'||ch=='?')fputc('\\',g->out);
            fputc(ch,g->out);
        }
    }
    print(g,"\"\n");
}
static void reference(Graph*g,void*p,int kind){if(!p)print(g,"NULL");else {size_t id=lookup(g,p);if(id==SIZE_MAX)y_fail(g->y,(YLoc){0},"missing C metadata reference");print(g,"((%s*)o[%zu])",ctypes[kind],id);}}
static void field(Graph*g,const char*prefix,const char*name,void*p,int kind){if(!p)return;print(g,"%s%s=",prefix,name);reference(g,p,kind);print(g,";\n");}
static void strfield(Graph*g,const char*prefix,const char*name,const char*p){if(!p)return;print(g,"%s%s=",prefix,name);text(g,p);print(g,";\n");}
static void num(Graph*g,const char*prefix,const char*name,int64_t v){if(!v)return;print(g,"%s%s=",prefix,name);if(v<0)print(g,"(-INT64_C(%" PRIu64 ")-1)",(uint64_t)(-(v+1)));else print(g,"INT64_C(%" PRIu64 ")",(uint64_t)v);print(g,";\n");}
static void location(Graph*g,const char*prefix,YLoc l){strfield(g,prefix,"file",l.file);num(g,prefix,"line",l.line);num(g,prefix,"column",l.column);}
static void vecfield(Graph*g,const char*prefix,const char*name,YVec v,int kind){
    if(!v.size)return;
    print(g,"%s%s.data=y_alloc(y,%zu*sizeof(void*));%s%s.size=%s%s.capacity=%zu;\n",prefix,name,v.size,prefix,name,prefix,name,v.size);
    for(size_t i=0;i<v.size;++i){print(g,"%s%s.data[%zu]=",prefix,name,i);if(kind<0){print(g,"(void*)");text(g,v.data[i]);}else reference(g,v.data[i],kind);print(g,";\n");}
}
static void emit_value(Graph*g,const char*prefix,YValue*v){
    field(g,prefix,"type",v->type,CT);field(g,prefix,"function",v->function,CF);field(g,prefix,"module",v->module,CE);
    num(g,prefix,"integer.negative",v->integer.negative);for(size_t i=0;i<16;++i)if(v->integer.words[i])print(g,"%sinteger.words[%zu]=UINT32_C(%" PRIu32 ");\n",prefix,i,v->integer.words[i]);
    if(v->real)print(g,"%sreal=%a;\n",prefix,v->real);num(g,prefix,"boolean",v->boolean);num(g,prefix,"character",v->character);
    if(v->text.data){print(g,"%stext.data=(char*)",prefix);string(g,v->text.data,v->text.size);print(g,";\n");}num(g,prefix,"text.size",(int64_t)v->text.size);
}
static void emit_object(Graph*g,size_t id){
    Object o=g->objects[id];char p[96],q[112];snprintf(p,sizeof(p),"((%s*)o[%zu])->",ctypes[o.kind],id);
#define R(name,kind) field(g,p,#name,x->name,kind)
#define S(name) strfield(g,p,#name,x->name)
#define I(name) num(g,p,#name,(int64_t)x->name)
#define V(name,kind) vecfield(g,p,#name,x->name,kind)
    switch(o.kind){
    case CN:{YNode*x=o.pointer;I(kind);I(token.kind);print(g,"%stoken.text.data=(char*)",p);string(g,x->token.text.data,x->token.text.size);print(g,";\n");I(token.text.size);snprintf(q,sizeof(q),"%stoken.loc.",p);location(g,q,x->token.loc);
        S(name);S(op);S(path);R(a,CN);R(b,CN);R(c,CN);R(first,CN);R(second,CN);R(third,CN);V(body,CN);V(left,CN);V(right,CN);
        if(x->kind!=YN_BLOCK)vecfield(g,p,"labels",x->labels,x->kind==YN_INDEX?CN:-1);
        R(type,CT);if(x->kind!=YN_SIZEOF){R(syntax,CT);}R(function,CF);R(module,CE);R(binding,CB);
        I(readonly);I(is_class);I(location);I(writable);I(fallback);I(copy_arg);I(readonly_path);I(ref_each);I(field);I(rhs_field);
        I(fixed_index);I(fixed_offset);
        if(native_plan(x))field(g,p,"scalar_plan",x->scalar_plan,CQ);
        if(x->argument_fields){print(g,"%sargument_fields=y_alloc(y,%zu*sizeof(int));\n",p,x->body.size);for(size_t i=0;i<x->body.size;++i)print(g,"%sargument_fields[%zu]=%d;\n",p,i,x->argument_fields[i]);}
        if(o.roles&1)print(g,"%snative_value=cv_%zu;\n",p,id);
        if(o.roles&4)print(g,"%snative_statement=cs_%zu;\n",p,id);
        if(o.roles&2)print(g,"%snative_place=cp_%zu;\n",p,id);
        break;}
    case CT:{YType*x=o.pointer;I(kind);S(name);I(bits);I(sign);R(element,CT);I(rank);
        if(x->shape){print(g,"%sshape=y_alloc(y,%zu*sizeof(int64_t));\n",p,x->rank);for(size_t i=0;i<x->rank;++i)print(g,"%sshape[%zu]=%" PRId64 ";\n",p,i,x->shape[i]);}
        if(x->strides){print(g,"%sstrides=y_alloc(y,%zu*sizeof(size_t));\n",p,x->rank);for(size_t i=0;i<x->rank;++i)print(g,"%sstrides[%zu]=%zu;\n",p,i,x->strides[i]);}
        V(params,CT);V(results,CT);V(fields,CP);V(methods,CF);R(scope,CE);R(destructor,CF);
        if(x->readonly){print(g,"%sreadonly=y_alloc(y,%zu*sizeof(bool));\n",p,x->params.size);for(size_t i=0;i<x->params.size;++i)print(g,"%sreadonly[%zu]=%d;\n",p,i,x->readonly[i]);}break;}
    case CE:{YEnv*x=o.pointer;R(parent,CE);R(owner,CT);S(file);if(!builtin_scope(g,x))V(bindings,CB);break;}
    case CB:{YBinding*x=o.pointer;S(name);R(type,CT);V(functions,CF);R(scope,CE);I(slot_index);I(readonly);I(is_type);I(initialized);I(borrowed);I(each_local);break;}
    case CF:{YFunction*x=o.pointer;S(name);S(library);S(external_symbol);V(params,CP);V(results,CT);R(body,CN);R(scope,CE);R(type,CT);R(owner,CT);I(external);I(mutates_shape);I(returns_position);I(result_readonly);snprintf(q,sizeof(q),"%sloc.",p);location(g,q,x->loc);
        if(x->builtin){print(g,"%sbuiltin=y_builtin_spec(",p);text(g,x->builtin->id);print(g,");\n");}break;}
    case CP:{YParam*x=o.pointer;S(name);R(type,CT);I(readonly);R(initial,CN);I(argument_field);snprintf(q,sizeof(q),"%sloc.",p);location(g,q,x->loc);break;}
    case CM:{YModule*x=o.pointer;S(file);R(scope,CE);R(tree,CN);I(phase);I(executed);break;}
    case CQ:{YScalarPlan*x=o.pointer;I(registers);V(symbols,CB);break;}
    }
#undef R
#undef S
#undef I
#undef V
}
static const char *const *find_template(const CTemplate*t,int kind){const char*const*fallback=NULL;for(;t->kind!=-2;++t){if(t->kind==kind)return t->lines;if(t->kind==-1)fallback=t->lines;}return fallback;}
static void lines(Graph*g,const char*const*body,int kind){
    if(!body)y_fail(g->y,(YLoc){0},"missing native operation template");
    for(;*body;++body){const char*s=*body;while(*s){const char*at=strstr(s,"n->kind");if(!at){fputs(s,g->out);break;}fwrite(s,1,(size_t)(at-s),g->out);print(g,"%d",kind);s=at+7;}}
}
static bool small_type(YType*t){return t&&(t->kind==Y_BOOL||(t->kind==Y_INT&&t->bits<=32));}
static void mark(Graph*,YNode*,unsigned);
static void mark_vector(Graph*g,YVec nodes,unsigned role){for(size_t i=0;i<nodes.size;++i)mark(g,nodes.data[i],role);}
static void mark(Graph*g,YNode*n,unsigned role){
    if(!n)return;size_t id=lookup(g,n);if(id==SIZE_MAX)y_fail(g->y,n->token.loc,"unregistered native operation");
    if(g->objects[id].roles&role)return;g->objects[id].roles|=role;
    if(role==2){
        if(n->kind==YN_CALL)mark(g,n,1);
        if(n->kind==YN_MEMBER||n->kind==YN_INDEX)
            mark(g,n->a,n->a->location?2:1);
        if(n->kind==YN_INDEX)mark_vector(g,n->body,1);
        return;
    }
    if(role==4){
        switch(n->kind){
        case YN_BLOCK:mark_vector(g,n->body,4);break;
        case YN_VARIABLE:mark(g,n->a,1);break;
        case YN_ASSIGN:mark_vector(g,n->left,2);mark_vector(g,n->right,1);break;
        case YN_IF:mark(g,n->a,1);mark(g,n->first,4);mark(g,n->second,4);break;
        case YN_WHILE:mark(g,n->a,1);mark(g,n->first,4);break;
        case YN_FOR:mark(g,n->a,1);mark(g,n->first,4);mark(g,n->second,4);mark(g,n->third,4);break;
        case YN_EACH:mark(g,n->a,n->a->location?2:1);if(!n->ref_each){if(n->first->kind==YN_VARIABLE)mark(g,n->first,4);else mark(g,n->first->a,2);}mark(g,n->second,4);break;
        case YN_SWITCH:mark(g,n->a,1);mark_vector(g,n->arms,4);break;
        case YN_RETURN:for(size_t i=0;i<n->right.size;++i){YNode*result=n->right.data[i];mark(g,result,1);if(result->location)mark(g,result,2);}break;
        case YN_FUNCTION:case YN_TYPE:case YN_ALIAS:case YN_EMPTY:case YN_IMPORT:case YN_BREAK:case YN_CONTINUE:break;
        default:mark(g,n,1);break;
        }return;
    }
    switch(n->kind){
    case YN_LITERAL:break;
    case YN_NAME:if(!n->function&&n->type&&n->type->kind!=Y_MODULE&&n->name&&n->name[0]!='$')mark(g,n,2);break;
    case YN_INDEX:if(n->op)mark(g,n->a,1);else mark(g,n,2);break;
    case YN_UNARY:mark(g,n->a,1);break;
    case YN_BINARY:mark(g,n->a,1);mark(g,n->b,1);break;
    case YN_CONDITIONAL:mark(g,n->a,1);mark(g,n->b,1);mark(g,n->c,1);break;
    case YN_MEMBER:mark(g,n->a,1);if(n->a->location)mark(g,n->a,2);if(n->a->kind==YN_INDEX&&n->a->op)mark(g,n->a->a,1);if(!n->function&&strcmp(n->name,"len"))mark(g,n,2);break;
    case YN_ARRAY:case YN_RECORD:case YN_NEW:mark_vector(g,n->body,1);break;
    case YN_CALL:
        mark(g,n->a,1);if(n->a&&n->a->a)mark(g,n->a->a,1);
        for(size_t i=0;i<n->body.size;++i){YNode*arg=n->body.data[i];mark(g,arg,1);if(arg->location)mark(g,arg,2);}break;
    case YN_SIZEOF:break;
    default:break;
    }
}
static bool fast_expression(Graph*g,YNode*n,const YCOptions*options){
    if(n->kind!=YN_BINARY||n->rhs_field||n->function)return false;
    bool small=small_type(n->a->type)&&small_type(n->b->type)&&small_type(n->type);
    bool floating=n->type&&n->type->kind==Y_FLOAT;
    if(!small&&!floating)return false;
    const char*op=n->op;if(!op)return false;
    print(g,"YValue a=y_eval(y,n->a);\n");
    if(!strcmp(op,"&&")||!strcmp(op,"||")){
        print(g,"if(%sa.boolean)return a;YValue b=y_eval(y,n->b);return b;\n",!strcmp(op,"&&")?"!":"");return true;
    }
    print(g,"YValue b=y_eval(y,n->b);\n");
    if(floating){
        print(g,"double x=a.type->kind==Y_INT?y_int_real(a.integer):a.real;double z=b.type->kind==Y_INT?y_int_real(b.integer):b.real;\n");
        if((options->checks&Y_CHECK_DIVISION)&&!strcmp(op,"/"))print(g,"if(z==0)y_fail(y,loc,\"division by zero\");\n");
        print(g,"double r=x%s z;",op);if(n->type->bits==32)print(g,"r=(double)(float)r;");
        if(options->checks&Y_CHECK_FINITE)print(g,"if(!isfinite(r))y_fail(y,loc,\"non-finite arithmetic result\");");
        print(g,"v.real=r==0?0:r;return v;\n");return true;
    }
    print(g,"int64_t x=a.type->kind==Y_BOOL?a.boolean:(a.integer.negative?-(int64_t)a.integer.words[0]:(int64_t)a.integer.words[0]);int64_t z=b.type->kind==Y_BOOL?b.boolean:(b.integer.negative?-(int64_t)b.integer.words[0]:(int64_t)b.integer.words[0]);\n");
    if(n->type->kind==Y_BOOL){print(g,"v.boolean=x%s z;return v;\n",op);return true;}
    if((options->checks&Y_CHECK_DIVISION)&&(!strcmp(op,"/")||!strcmp(op,"%")))print(g,"if(!z)y_fail(y,loc,\"division by zero\");\n");
    bool shift=!strcmp(op,"<<")||!strcmp(op,">>");
    if(shift&&(options->checks&Y_CHECK_SHIFT))print(g,"if(z<0||z>=%d)y_fail(y,loc,\"invalid shift count\");\n",n->type->bits);
    if(!strcmp(op,"<<")&&(options->checks&Y_CHECK_SHIFT))print(g,"if(x<0)y_fail(y,loc,\"left shift requires nonnegative value\");\n");
    if(!strcmp(op,"<<"))print(g,"int64_t r=x*(INT64_C(1)<<(unsigned)z);\n");
    else if(!strcmp(op,">>"))print(g,"int64_t factor=INT64_C(1)<<(unsigned)z;int64_t r=x>=0?x/factor:-((-x+factor-1)/factor);\n");
    else if(!strcmp(op,"*")&&!n->type->sign){
        print(g,"uint64_t product=(uint64_t)x*(uint64_t)z;\n");
        if(options->checks&Y_CHECK_OVERFLOW)print(g,"if(product>UINT64_C(%" PRIu64 "))y_fail(y,loc,\"integer overflow or conversion outside target range\");\n",(UINT64_C(1)<<n->type->bits)-1);
        print(g,"int64_t r=(int64_t)product;\n");
    }
    else print(g,"int64_t r=x%s z;\n",op);
    if(options->checks&Y_CHECK_OVERFLOW){int64_t minimum=n->type->sign?-(INT64_C(1)<<(n->type->bits-1)):0;uint64_t maximum=(UINT64_C(1)<<(n->type->bits-(n->type->sign?1:0)))-1;
        print(g,"if(r<(-INT64_C(%" PRIu64 "))||r>INT64_C(%" PRIu64 "))y_fail(y,loc,\"integer overflow or conversion outside target range\");\n",(uint64_t)(-minimum),maximum);}
    print(g,"v.integer=y_int(r);return v;\n");return true;
}
static void checked_value(Graph*g,const char*name,YType*type){
    if(type->kind==Y_BOOL){print(g,"%s=!!%s;\n",name,name);return;}
    if(!(g->options->checks&Y_CHECK_OVERFLOW))return;
    uint64_t low=type->sign?UINT64_C(1)<<(type->bits-1):0;
    uint64_t high=(UINT64_C(1)<<(type->bits-(type->sign?1:0)))-1;
    print(g,"if(%s<(-INT64_C(%" PRIu64 "))||%s>INT64_C(%" PRIu64 "))y_fail(y,loc,\"integer overflow or conversion outside target range\");\n",name,low,name,high);
}
static void checked_register(Graph*g,unsigned reg,YType*type){
    char name[32];snprintf(name,sizeof(name),"r%u",reg);checked_value(g,name,type);
}
static void native_binary(Graph*g,YScalarInstruction*op){
    static const char*ops[]={"","+","-","*","/","%","<<",">>","&","|","^","==","!=","<","<=",">",">=","&&","||"};
    unsigned code=op->arithmetic,out=op->out,a=op->a,b=op->b;YType*t=op->site->type;
    if(code<1||code>=sizeof(ops)/sizeof(*ops))y_fail(g->y,op->site->token.loc,"unsupported native integer operator");
    if((code==4||code==5)&&(g->options->checks&Y_CHECK_DIVISION))print(g,"if(!r%u)y_fail(y,loc,\"division by zero\");\n",b);
    if((code==6||code==7)&&(g->options->checks&Y_CHECK_SHIFT))print(g,"if(r%u<0||r%u>=%d)y_fail(y,loc,\"invalid shift count\");\n",b,b,t->bits);
    if(code==6&&(g->options->checks&Y_CHECK_SHIFT))print(g,"if(r%u<0)y_fail(y,loc,\"left shift requires nonnegative value\");\n",a);
    if(code==3&&!t->sign){
        print(g,"uint64_t product=(uint64_t)r%u*(uint64_t)r%u;\n",a,b);
        if(g->options->checks&Y_CHECK_OVERFLOW)print(g,"if(product>UINT64_C(%" PRIu64 "))y_fail(y,loc,\"integer overflow or conversion outside target range\");\n",(UINT64_C(1)<<t->bits)-1);
        print(g,"r%u=(int64_t)product;\n",out);
    }else if(code==6)print(g,"r%u=r%u*(INT64_C(1)<<(unsigned)r%u);\n",out,a,b);
    else if(code==7)print(g,"int64_t factor=INT64_C(1)<<(unsigned)r%u;r%u=r%u>=0?r%u/factor:-((-r%u+factor-1)/factor);\n",b,out,a,a,a);
    else print(g,"r%u=r%u%s r%u;\n",out,a,ops[code],b);
    if(t->kind!=Y_BOOL)checked_register(g,out,t);
}
static size_t *native_packed_arrays(Graph*g,YScalarPlan*p){
    (void)g;return p->packed_sizes;
}
static void native_pack_access(Graph*g,size_t symbol,size_t count){
    print(g,"if(!packed[%zu].storage)y_c_scalar_pack_load(c,&packed[%zu],%zu,site,%zu);\n",symbol,symbol,symbol,count);
}
static void native_scalar(Graph*g,YNode*node,size_t id){
    YScalarPlan*p=node->scalar_plan;size_t*packed=native_packed_arrays(g,p);
    bool*private=p->private_scalars;bool has_private=false;
    for(size_t i=0;i<p->symbols.size;++i)if(private[i])has_private=true;
    size_t*places=y_alloc(g->y,p->registers*sizeof(*places));bool has_packed=false;
    for(size_t i=0;i<p->symbols.size;++i)if(packed[i])has_packed=true;
    for(size_t i=0;i<p->count;++i){YScalarInstruction*op=&p->code[i];
        if(op->op==IR_LOCATE&&packed[op->immediate])places[op->out]=(size_t)op->immediate+1;
    }
    print(g,"static YFlow cf_%zu(Y*y,YNode*n){YFlow result={0};YCScalar context;YCScalar*c=&context;y_c_scalar_begin(y,n->scalar_plan,c);\n",id);
    if(has_packed){
        print(g,"YCPacked packed[%zu]={0};c->packed=packed;c->packed_count=%zu;\n",p->symbols.size,p->symbols.size);
        for(size_t i=0;i<p->symbols.size;++i)if(packed[i])print(g,"int64_t pa%zu[%zu]={0};packed[%zu].values=pa%zu;\n",i,packed[i],i,i);
        for(size_t i=0;i<p->registers;++i)if(places[i])print(g,"int64_t*pl%zu=NULL;\n",i);
    }
    for(size_t i=0;i<p->registers;++i){
        print(g,"int64_t r%zu=",i);
        if(i<p->symbols.size)print(g,"c->values[%zu]",i);
        else {int64_t value=0;for(size_t k=0;k<p->constants.size;++k){YScalarConstant*constant=p->constants.data[k];if(constant->reg==i){value=constant->value;break;}}
            if(value<0)print(g,"(-INT64_C(%" PRIu64 ")-1)",(uint64_t)(-(value+1)));else print(g,"INT64_C(%" PRIu64 ")",(uint64_t)value);}
        print(g,";\n");
    }
    if(has_private){
        print(g,"YCNumber numbers[%zu]={0};c->numbers=numbers;c->number_count=%zu;\n",p->symbols.size,p->symbols.size);
        for(size_t i=0;i<p->symbols.size;++i)if(private[i])print(g,"numbers[%zu].value=&r%zu;\n",i,i);
    }
    for(size_t i=0;i<p->count;++i){YScalarInstruction*op=&p->code[i];unsigned out=op->out,a=op->a;
        source_line(g,op->site->token.loc);
        print(g,"L%zu:;{YNode*site=",i);reference(g,op->site,CN);print(g,";YLoc loc=site->token.loc;\n");
        switch(op->op){
        case IR_READ_SYMBOL:if(g->options->checks&Y_CHECK_LIFETIME){
            if(private[a])print(g,"if(!numbers[%u].cell)y_c_scalar_fast_check(c,%u,false,loc);\n",a,a);
            else print(g,"y_c_scalar_fast_check(c,%u,false,loc);\n",a);
        }break;
        case IR_MOVE:print(g,"r%u=r%u;\n",out,a);break;
        case IR_BINARY:native_binary(g,op);break;
        case IR_NEG:print(g,"r%u=-r%u;\n",out,a);checked_register(g,out,op->site->type);break;
        case IR_NOT:print(g,"r%u=!r%u;\n",out,a);break;
        case IR_BITNOT:
            if(op->site->type->sign)print(g,"r%u=-1-r%u;\n",out,a);
            else print(g,"r%u=INT64_C(%" PRIu64 ")^r%u;\n",out,(UINT64_C(1)<<op->site->type->bits)-1,a);break;
        case IR_CAST:print(g,"r%u=r%u;\n",out,a);checked_register(g,out,op->site->type);break;
        case IR_CHECK:
            if(private[a])print(g,"if(!numbers[%u].cell)y_c_scalar_fast_check(c,%u,true,loc);\n",a,a);
            else print(g,"y_c_scalar_fast_check(c,%u,true,loc);\n",a);break;
        case IR_INIT:case IR_INIT_ARRAY:
            if(op->op==IR_INIT){
                print(g,"int64_t initial=r%u;\n",a);checked_value(g,"initial",op->site->type);
                print(g,"if(!numbers[%u].cell){y_c_scalar_fast_init(c,site,%u,initial);numbers[%u].cell=c->cells[%u];}r%u=initial;\n",out,out,out,out,out);break;
            }
            if(op->op==IR_INIT_ARRAY&&packed[out])print(g,"y_c_scalar_pack_flush(&packed[%u]);\n",out);
            print(g,"y_c_scalar_init(c,site,%u,",out);if(op->op==IR_INIT_ARRAY)print(g,"0");else print(g,"r%u",a);
            print(g,",%s);r%u=c->values[%u];\n",op->op==IR_INIT_ARRAY?"true":"false",out,out);
            if(op->op==IR_INIT_ARRAY&&packed[out])print(g,"memset(pa%u,0,sizeof(pa%u));packed[%u].storage=c->arrays[%u];packed[%u].size=%zu;\n",out,out,out,out,out,packed[out]);break;
        case IR_STORE:{YNode*target=op->site->left.data[0];
            if(private[out]){
                /* Validate before committing the C register: the unwind view
                   must retain the old value when assignment itself fails. */
                print(g,"int64_t stored=r%u;\n",a);checked_value(g,"stored",target->type);
                print(g,"r%u=stored;if(!numbers[%u].cell)y_c_scalar_fast_write(c,c->cells[%u],stored,loc);\n",out,out,out);break;
            }
            print(g,"r%u=r%u;\n",out,a);checked_register(g,out,target->type);
            print(g,"y_c_scalar_fast_write(c,c->cells[%u],r%u,loc);\n",out,out);break;}
        case IR_BASE:
            if(packed[op->immediate])native_pack_access(g,(size_t)op->immediate,packed[op->immediate]);
            else print(g,"y_c_scalar_cached_array(c,%" PRId64 ",site);\n",op->immediate);break;
        case IR_GET:case IR_LOCATE:
            if(packed[op->immediate]){
                size_t symbol=(size_t)op->immediate,count=packed[symbol];native_pack_access(g,symbol,count);
                print(g,"size_t offset=%zu;\n",op->site->fixed_offset);
                if(!op->site->fixed_index){
                    print(g,"int64_t index=r%u;if(index<0)index+=%zu;\n",a,count);
                    if(g->options->checks&Y_CHECK_BOUNDS)print(g,"if(index<0||index>=%zu)y_fail(y,loc,\"array index out of bounds\");\n",count);
                    print(g,"offset=(size_t)index;\n");
                }
                if(op->op==IR_GET)print(g,"r%u=pa%zu[offset];\n",out,symbol);
                else print(g,"pl%u=&pa%zu[offset];\n",out,symbol);
                break;
            }
            print(g,"YAggregate*array=y_c_scalar_cached_array(c,%" PRId64 ",site);size_t offset=%zu;\n",op->immediate,op->site->fixed_offset);
            if(!op->site->fixed_index){
                print(g,"int64_t index=r%u,length=array->shape[0];if(index<0)index+=length;\n",a);
                if(g->options->checks&Y_CHECK_BOUNDS)print(g,"if(index<0||index>=length)y_fail(y,loc,\"array index out of bounds\");\n");
                print(g,"offset=(size_t)index;\n");
            }
            if(op->op==IR_GET)print(g,"r%u=y_item_integer(array,offset);\n",out);
            else print(g,"c->locations[%u]=y_item(y,array,offset);\n",out);break;
        case IR_LOAD_LOCATION:
            if(places[a])print(g,"r%u=*pl%u;\n",out,a);
            else print(g,"r%u=y_c_scalar_fast_read(c,c->locations[%u],loc);\n",out,a);break;
        case IR_STORE_LOCATION:{YNode*target=op->site->left.data[0];
            // A private temporary preserves the source register for other uses.
            print(g,"int64_t saved=r%u;\n",a);
            checked_register(g,a,target->type);
            if(places[out])print(g,"*pl%u=r%u;\n",out,a);
            else print(g,"y_c_scalar_fast_write(c,c->locations[%u],r%u,loc);\n",out,a);
            print(g,"r%u=saved;\n",a);break;}
        case IR_LENGTH:
            if(packed[op->immediate]){native_pack_access(g,(size_t)op->immediate,packed[op->immediate]);print(g,"r%u=%zu;\n",out,packed[op->immediate]);}
            else print(g,"r%u=(int64_t)y_c_scalar_cached_array(c,%" PRId64 ",site)->size;\n",out,op->immediate);break;
        case IR_JUMP:print(g,"goto L%" PRId64 ";\n",op->immediate);break;
        case IR_ZERO:print(g,"if(!r%u)goto L%" PRId64 ";\n",a,op->immediate);break;
        case IR_NONZERO:print(g,"if(r%u)goto L%" PRId64 ";\n",a,op->immediate);break;
        case IR_RETURN:
            for(size_t k=0;k<out;++k){unsigned reg=(unsigned)((uintptr_t)p->returns.data[(size_t)op->immediate+k]-1);YNode*expression=op->site->right.data[k];
                print(g,"YValue returned_%zu={0};returned_%zu.type=",k,k);reference(g,expression->type,CT);print(g,";\n");
                if(expression->type->kind==Y_BOOL)print(g,"returned_%zu.boolean=r%u!=0;\n",k,reg);
                else print(g,"returned_%zu.integer=y_int(r%u);\n",k,reg);
                print(g,"y_flow_append(y,&result,returned_%zu);\n",k);
            }
            print(g,"result.flow=1;y_c_scalar_finish(c);return result;\n");break;
        default:y_fail(g->y,op->site->token.loc,"unsupported native scalar instruction");
        }
        print(g,"}\n");
    }
    print(g,"L%zu:;y_c_scalar_finish(c);return result;}\n",p->count);
}
#include "emit_numeric.inc"
#include "modules.inc"

static void emit_switch(Graph *g, YNode *node) {
    YType *type = node->a->type;
    bool wide = type->kind == Y_INT && type->bits > 64;
    YNode *fallback = NULL;
    print(g,"YValue selector=y_eval(y,n->a);\n");
    if (type->kind == Y_BOOL) print(g,"switch((unsigned)selector.boolean){\n");
    else if (type->kind == Y_CHAR) print(g,"switch(selector.character){\n");
    else if (!wide) {
        print(g,"uint64_t key=((uint64_t)selector.integer.words[1]<<32)|selector.integer.words[0];\n");
        print(g,"switch(selector.integer.negative ? UINT64_C(0)-key : key){\n");
    }
    for(size_t i=0;i<node->arms.size;++i){
        YNode *arm=node->arms.data[i];
        if(arm->fallback){fallback=arm;continue;}
        for(size_t j=0;j<arm->labels.size;++j){
            YNode *label=arm->labels.data[j];
            source_line(g,label->token.loc);
            YInt value=y_case_constant(g->y,label);
            if(wide){
                print(g,"if(y_int_compare(selector.integer,(YInt){.negative=%d,.words={",value.negative);
                for(size_t k=1;k<sizeof(value.words)/sizeof(value.words[0]);++k)
                    if(value.words[k])print(g,"[%zu]=UINT32_C(%" PRIu32 "),",k,value.words[k]);
                print(g,"[0]=UINT32_C(%" PRIu32 ")}})==0)return y_exec(y,",value.words[0]);
                reference(g,arm,CN);
                print(g,");\n");
            }else{
                uint64_t key=((uint64_t)value.words[1]<<32)|value.words[0];
                print(g,"case UINT64_C(%" PRIu64 "):\n",value.negative ? UINT64_C(0)-key : key);
            }
        }
        if(!wide){
            print(g,"return y_exec(y,");
            reference(g,arm,CN);
            print(g,");\n");
        }
    }
    if(!wide)print(g,"default:\n");
    print(g,"return y_exec(y,");
    reference(g,fallback,CN);
    print(g,wide?");\n":");\n}\n");
}
static void emit_operations(Graph*g,size_t unit){
    const YCOptions*options=g->options;
    raw_emit_leaves(g,unit);
    for(size_t i=0;i<g->size;++i)if(g->objects[i].unit==unit&&g->objects[i].kind==CN&&(g->objects[i].roles&4)&&raw_region(g->objects[i].pointer))raw_emit_region(g,g->objects[i].pointer,i);
    for(size_t i=0;i<g->size;++i)if(g->objects[i].unit==unit&&g->objects[i].kind==CN&&(g->objects[i].roles&4)&&native_plan(g->objects[i].pointer))native_scalar(g,g->objects[i].pointer,i);
    for(size_t i=0;i<g->size;++i)if(g->objects[i].unit==unit&&g->objects[i].kind==CN){YNode*n=g->objects[i].pointer;
        if(g->objects[i].roles&1){source_line(g,n->token.loc);print(g,"static YValue cv_%zu(Y*y,YNode*n){YLoc loc=n->token.loc;YValue v={0};v.type=n->type;\n",i);
            if(n->kind==YN_LITERAL){
                emit_value(g,"v.",n->literal_value);
                print(g,"return v;\n");
            }else if(n->kind==YN_NAME&&n->type&&n->type->kind==Y_MODULE){
                YBinding *binding=n->binding;
                if(!binding||!binding->constant||!binding->constant->module)
                    y_fail(g->y,n->token.loc,"missing checked module binding");
                field(g,"v.","module",binding->constant->module,CE);
                print(g,"return v;\n");
            }else if(n->kind==YN_SIZEOF){
                size_t bytes,alignment;
                y_layout(g->y,n->syntax,&bytes,&alignment,n->token.loc);
                print(g,"v.integer.words[0]=UINT32_C(%" PRIu32 ");v.integer.words[1]=UINT32_C(%" PRIu32 ");return v;\n",
                      (uint32_t)bytes,(uint32_t)((uint64_t)bytes>>32));
            }else if(n->kind==YN_CALL){
                if(!n->op)print(g,"return c_call(y,n);\n");
                else if(!strcmp(n->op,"statement"))print(g,"return y_eval(y,n->a);\n");
                else if(!strcmp(n->op,"cast"))print(g,"return y_convert(y,y_eval(y,n->body.data[0]),n->type,loc);\n");
                else if(!strcmp(n->op,"resource"))lines(g,c_call_resource,n->kind);
                else if(!strcmp(n->op,"cstr"))lines(g,c_call_cstr,n->kind);
                else if(!strcmp(n->op,"append")||!strcmp(n->op,"pop"))lines(g,c_call_array,n->kind);
                else y_fail(g->y,n->token.loc,"unimplemented C intrinsic: %s",n->op);
            }else if(!fast_expression(g,n,options))lines(g,find_template(c_value_templates,n->kind),n->kind);
            print(g,"}\n");}
        if(g->objects[i].roles&4){source_line(g,n->token.loc);print(g,"static YFlow cs_%zu(Y*y,YNode*n){YFlow next={0};YLoc loc=n->token.loc;if(++y->steps>y->step_limit)y_fail(y,loc,\"execution step limit exceeded\");\n",i);
            if(native_plan(n))print(g,"if(!y->objects.size&&y->step_limit==UINT64_MAX&&(!y->active||!y->active->returns_position))return cf_%zu(y,n);\n",i);
            else if(raw_region(n))print(g,"if(!y->objects.size&&y->step_limit==UINT64_MAX&&(!y->active||!y->active->returns_position)){nr_region_%zu(y);return next;}\n",i);
            print(g,"do{\n");
            if(n->kind==YN_IMPORT)emit_import(g,n);
            else if(n->kind==YN_SWITCH)emit_switch(g,n);
            else lines(g,find_template(c_statement_templates,n->kind),n->kind);
            print(g,"}while(0);return next;}\n");}
        if(g->objects[i].roles&2){source_line(g,n->token.loc);print(g,"static YCell *cp_%zu(Y*y,YNode*n){\n",i);lines(g,find_template(c_place_templates,n->kind),n->kind);print(g,"}\n");}
    }
}

#include "emit_direct.inc"
#include "y1_plugin_vm.h"
#include "emit_plugin.inc"

void y_emit_c(Y*y,YNode*root,const char*directory,const YCOptions*options,YCOutput*output){
    Graph g={0};g.y=y;g.options=options;g.output=output;g.map_capacity=1024;g.map=y_alloc(y,g.map_capacity*sizeof(*g.map));
    collect_modules(&g,root,directory);y_c_libraries(y,output);
    object(&g,root,CN);object(&g,y->prelude,CE);object(&g,y->globals,CE);vector(&g,y->types,CT);vector(&g,y->modules,CM);
    mark(&g,root,4);
    for(size_t i=0;i<g.size;++i){Object*obj=&g.objects[i];if(obj->kind==CF){YFunction*f=obj->pointer;mark(&g,f->body,4);}else if(obj->kind==CP){YParam*p=obj->pointer;mark(&g,p->initial,1);}else if(obj->kind==CM){YModule*m=obj->pointer;mark(&g,m->tree,4);}}
    assign_units(&g);y_c_exports(y,output);
    YCModule *entry_module = output->modules.data[0];
    YVec plugin_types = {0};
    size_t plugin_functions = 0;
    if (options->plugin_module) {
        if (output->resources.size)
            y_fail(y, (YLoc){entry_module->file, 1, 1}, "[E1911] plugins cannot use relative C library mappings");
        plugin_functions = check_plugin_exports(&g, entry_module, &plugin_types);
    } else if (emit_direct_program(&g)) return;
    emit_program_header(&g);
    emit_modules(&g,emit_module);
    open_output(&g,output->main_file,true);
    print(&g,"#include \"_program.h\"\n");
    for(size_t i=0;i<output->modules.size;++i){print(&g,"#include ");text(&g,include_name(&g,output->main_file,((YCModule*)output->modules.data[i])->h_file));print(&g,"\n");}
    if (options->plugin_module)
        fputs("#include \"y1_plugin_vm.h\"\nvoid **y1_program_objects;\n", g.out);
    else print(&g,"void *y1_program_objects[%zu];\n",g.size);
    emit_prototypes(&g,SIZE_MAX);
    emit_metadata(&g,SIZE_MAX,"y1_shared");
    emit_operations(&g,SIZE_MAX);
    if (options->plugin_module) {
        print(&g, "static void initialize_program(Y *y) {\n"
                  "y->native_program=true;y->native_checks=%u;y->step_limit=UINT64_MAX;"
                  "y->next_collection=128;y1_srand(y_runtime(y),1);"
                  "y->executable_directory=\"\";y->stdlib=\"\";y->entry=", options->checks);
        text(&g,y->entry); fputs(";\n",g.out);
    } else {
    print(&g,"static int native_start(int argc,char**argv){Y*y=calloc(1,sizeof(*y));if(!y)return 1;int result=0;if(setjmp(y->failure)){fprintf(stderr,\"%%s:%%d:%%d: error: %%s\\n\",y->error_loc.file?y->error_loc.file:argv[0],y->error_loc.line,y->error_loc.column,y->error);result=1;goto done;}y->native_program=true;y->native_checks=%u;y->step_limit=UINT64_MAX;y->next_collection=128;y1_srand(y_runtime(y),1);y_binary_stdio();y->argc=argc-1;y->argv=argv+1;char*executable=y_executable_file(y,argv[0]);y->entry=",options->checks);
    text(&g,y->entry);print(&g,";y->executable_directory=y_string(y,executable,strlen(executable));char*slash=strrchr((char*)y->executable_directory,'/');char*back=strrchr((char*)y->executable_directory,'\\\\');if(back&&(!slash||back>slash))slash=back;if(slash)*slash=0;char*library_directory=y_alloc(y,strlen(executable)+5);sprintf(library_directory,\"%%s.lib\",executable);y->stdlib=library_directory;\n");
    print(&g,"Y1String*args=y_alloc(y,(size_t)y->argc*sizeof(*args));for(int i=0;i<y->argc;++i)args[i]=(Y1String){argv[i+1],strlen(argv[i+1])};y_runtime_check(y,y1_context_set_args(y_runtime(y),(Y1Strings){args,(size_t)y->argc}),(YLoc){0});\n");
    }
    print(&g,"Y1_AOT_ABI_LINK();y1_shared__allocate(y);\n");
    for(size_t i=0;i<output->modules.size;++i)print(&g,"%s__allocate(y);\n",((YCModule*)output->modules.data[i])->symbol);
    print(&g,"y1_shared__initialize(y);\n");
    for(size_t i=0;i<output->modules.size;++i)print(&g,"%s__initialize(y);\n",((YCModule*)output->modules.data[i])->symbol);
    vecfield(&g,"y->","types",y->types,CT);vecfield(&g,"y->","modules",y->modules,CM);
    for(size_t i=0;i<y->functions.size;++i)if(lookup(&g,y->functions.data[i])!=SIZE_MAX){print(&g,"y_push(y,&y->functions,");reference(&g,y->functions.data[i],CF);print(&g,");\n");}
    for(size_t i=0;i<y->builtins.size;++i)if(lookup(&g,y->builtins.data[i])!=SIZE_MAX){print(&g,"y_push(y,&y->builtins,");reference(&g,y->builtins.data[i],CF);print(&g,");\n");}
    field(&g,"y->","prelude",y->prelude,CE);field(&g,"y->","current",y->globals,CE);field(&g,"y->","globals",y->globals,CE);field(&g,"y->","boolean_type",y->boolean_type,CT);
    if(output->configuration&&*output->configuration){print(&g,"y_native_configuration(y,");text(&g,output->configuration);print(&g,");\n");}
    if (options->plugin_module) {
        print(&g, "y_native_link_all(y);%s__module_main(y);\n}\n", entry_module->symbol);
        emit_plugin(&g, entry_module, plugin_functions, &plugin_types);
    } else {
    print(&g,"y_native_link_all(y);%s__module_main(y);y_collect(y,true);done:y_destroy(y);free(y);return result;}\n",((YCModule*)output->modules.data[0])->symbol);
    if(options->embedded_entry)fputs("int y1_g0x_entry(int argc,char **argv){return native_start(argc,argv);}\n",g.out);
    else for(const char*const*p=c_main_lines;*p;++p)fputs(*p,g.out);
    }
    finish_source(&g,output->main_file);
}
