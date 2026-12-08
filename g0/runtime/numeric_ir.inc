/* Checked mixed numeric register plans. All language writes commit immediately;
   registers cache independent scalar slots, never array element values. Regions
   with collection or observable budgets retain the checked AST executor. */
#ifndef Y1_AOT_ONLY
enum { NI_READ,NI_CHECK,NI_INIT,NI_STORE,NI_CONSTANT,NI_COPY,NI_CONVERT,
       NI_BINARY,NI_NEG,NI_NOT,NI_BITNOT,NI_BASE,NI_INDEX,NI_GET,NI_PUT,
       NI_LENGTH,NI_MATH,NI_JUMP,NI_ZERO,NI_NONZERO,
       NI_ADD64,NI_SUB64,NI_MUL64,NI_DIV64 };
typedef struct {
    unsigned char op,arithmetic;
    uint16_t out,a,b;
    size_t immediate;
    double constant;
    YType *from,*type;
    YNode *site;
} NumericInstruction;
typedef struct {
    NumericInstruction *code;
    size_t count,capacity,registers;
    YVec symbols,constants;
    bool failed;
} NumericPlan;
typedef struct {Y *y;NumericPlan *plan;IRLoop *loop;} NumericBuilder;
typedef struct {uint16_t reg;double value;} NumericConstant;
typedef struct {YAggregate *array;size_t index;} NumericPlace;
typedef struct {
    size_t capacity;
    double *values;
    bool *ready,*writable;
    YBinding **bindings;
    YAggregate **arrays;
    NumericPlace *places;
} NumericExecution;
static uint16_t ni_temp(NumericBuilder *b) {
    if(b->plan->registers>=UINT16_MAX){b->plan->failed=true;return 0;}
    return (uint16_t)b->plan->registers++;
}
static uint16_t ni_symbol(NumericBuilder *b,YNode *n) {
    for(size_t i=0;i<b->plan->symbols.size;++i)
        if(b->plan->symbols.data[i]==n->binding)return (uint16_t)i;
    b->plan->failed=true;return 0;
}
static uint16_t ni_constant(NumericBuilder *b,double value) {
    for(size_t j=0;j<b->plan->constants.size;++j){
        NumericConstant *c=b->plan->constants.data[j];if(c->value==value)return c->reg;
    }
    NumericConstant *c=y_alloc(b->y,sizeof(*c));c->reg=ni_temp(b);c->value=value;
    y_push(b->y,&b->plan->constants,c);return c->reg;
}
static size_t ni_emit(NumericBuilder *b,unsigned char op,YNode *n,uint16_t out,uint16_t a,uint16_t c,size_t imm) {
    NumericPlan *p=b->plan;
    if(p->failed || p->count>=100000){p->failed=true;return 0;}
    if(p->count==p->capacity){
        size_t count=p->capacity?p->capacity*2:64;
        NumericInstruction *code=y_alloc(b->y,count*sizeof(*code));
        if(p->count)memcpy(code,p->code,p->count*sizeof(*code));p->code=code;p->capacity=count;
    }
    size_t at=p->count++;p->code[at]=(NumericInstruction){0};
    NumericInstruction *i=&p->code[at];i->op=op;i->out=out;i->a=a;i->b=c;i->immediate=imm;i->site=n;i->type=n?n->type:NULL;
    return at;
}
static void ni_patch(NumericBuilder *b,size_t at,size_t target){if(!b->plan->failed)b->plan->code[at].immediate=target;}
static void ni_patches(NumericBuilder *b,YVec v,size_t target){
    for(size_t i=0;i<v.size;++i)ni_patch(b,(size_t)(uintptr_t)v.data[i]-1,target);
}
static uint16_t ni_expression(NumericBuilder *,YNode *);
static uint16_t ni_convert(NumericBuilder *b,YNode *n,uint16_t input,YType *from,YType *to) {
    if(from==to)return input;
    uint16_t out=ni_temp(b);size_t at=ni_emit(b,NI_CONVERT,n,out,input,0,0);
    b->plan->code[at].from=from;b->plan->code[at].type=to;return out;
}
static uint16_t ni_array(NumericBuilder *b,YNode *n) {
    uint16_t place=ni_temp(b);ni_emit(b,NI_BASE,n,place,ni_symbol(b,n->a),0,0);
    for(size_t i=0;i<n->body.size;++i){
        uint16_t index=ni_expression(b,n->body.data[i]);ni_emit(b,NI_INDEX,n,place,index,0,i);
    }
    return place;
}
static uint16_t ni_binary(NumericBuilder *b,YNode *n,unsigned char arithmetic,YType *type,uint16_t a,uint16_t c) {
    unsigned char op=NI_BINARY;
    if(type->kind==Y_FLOAT && type->bits==64 && arithmetic>=FS_ADD && arithmetic<=FS_DIV)
        op=(unsigned char)(NI_ADD64+arithmetic-FS_ADD);
    uint16_t out=ni_temp(b);size_t at=ni_emit(b,op,n,out,a,c,0);
    b->plan->code[at].arithmetic=arithmetic;b->plan->code[at].type=type;return out;
}
static uint16_t ni_expression(NumericBuilder *b,YNode *n) {
    if(b->plan->failed)return 0;
    uint16_t a=0,c=0,out;
    switch(n->kind){
    case YN_NAME:
        a=ni_symbol(b,n);ni_emit(b,NI_READ,n,0,a,0,0);return a;
    case YN_LITERAL:{
        return ni_constant(b,n->type->kind==Y_FLOAT?n->literal_value->real:
            n->type->kind==Y_BOOL?n->fast_opcode:(double)narrow_value(n->literal_value));
    }
    case YN_INDEX:
        a=ni_array(b,n);out=ni_temp(b);ni_emit(b,NI_GET,n,out,a,0,0);return out;
    case YN_MEMBER:
        out=ni_temp(b);ni_emit(b,NI_LENGTH,n,out,ni_symbol(b,n->a),0,0);return out;
    case YN_CALL:
        a=ni_expression(b,n->body.data[0]);
        if(n->op && !strcmp(n->op,"cast"))return ni_convert(b,n,a,((YNode *)n->body.data[0])->type,n->type);
        if(n->body.size==2)c=ni_expression(b,n->body.data[1]);
        out=ni_temp(b);ni_emit(b,NI_MATH,n,out,a,c,0);return out;
    case YN_UNARY:
        a=ni_expression(b,n->a);out=ni_temp(b);
        ni_emit(b,n->op[0]=='-'?NI_NEG:n->op[0]=='!'?NI_NOT:n->op[0]=='~'?NI_BITNOT:NI_COPY,n,out,a,0,0);return out;
    case YN_CONDITIONAL:{
        a=ni_expression(b,n->a);out=ni_temp(b);size_t alternate=ni_emit(b,NI_ZERO,n,0,a,0,0);
        c=ni_expression(b,n->b);c=ni_convert(b,n,c,n->b->type,n->type);ni_emit(b,NI_COPY,n,out,c,0,0);
        size_t end=ni_emit(b,NI_JUMP,n,0,0,0,0);ni_patch(b,alternate,b->plan->count);
        c=ni_expression(b,n->c);c=ni_convert(b,n,c,n->c->type,n->type);ni_emit(b,NI_COPY,n,out,c,0,0);
        ni_patch(b,end,b->plan->count);return out;
    }
    case YN_BINARY:
        a=ni_expression(b,n->a);
        if(n->fast_opcode==FS_LAND || n->fast_opcode==FS_LOR){
            out=ni_temp(b);ni_emit(b,NI_COPY,n,out,a,0,0);
            size_t end=ni_emit(b,n->fast_opcode==FS_LAND?NI_ZERO:NI_NONZERO,n,0,a,0,0);
            c=ni_expression(b,n->b);ni_emit(b,NI_COPY,n,out,c,0,0);ni_patch(b,end,b->plan->count);return out;
        }
        c=ni_expression(b,n->b);return ni_binary(b,n,n->fast_opcode,n->type,a,c);
    default:b->plan->failed=true;return 0;
    }
}
static void ni_statement(NumericBuilder *b,YNode *n) {
    if(!n || b->plan->failed)return;
    switch(n->kind){
    case YN_EMPTY:return;
    case YN_BLOCK:
        for(size_t i=0;i<n->body.size;++i)ni_statement(b,n->body.data[i]);return;
    case YN_VARIABLE:{
        uint16_t value;
        if(n->a)value=ni_expression(b,n->a);
        else value=ni_constant(b,0);
        if(n->a)value=ni_convert(b,n,value,n->a->type,n->type);
        ni_emit(b,NI_INIT,n,ni_symbol(b,n),value,0,0);return;
    }
    case YN_ASSIGN:{
        YNode *target=n->left.data[0],*right=n->right.data[0];bool named=target->kind==YN_NAME;
        uint16_t place=named?ni_symbol(b,target):ni_array(b,target),old=place;
        if(named)ni_emit(b,NI_CHECK,target,0,place,0,0);
        else if(n->fast_opcode){old=ni_temp(b);ni_emit(b,NI_GET,target,old,place,0,0);}
        uint16_t value=ni_expression(b,right);YType *from=right->type;
        if(n->fast_opcode){from=n->syntax?n->syntax:target->type;value=ni_binary(b,n,n->fast_opcode,from,old,value);}
        value=ni_convert(b,n,value,from,target->type);
        ni_emit(b,named?NI_STORE:NI_PUT,target,place,value,0,0);return;
    }
    case YN_IF:{
        uint16_t condition=ni_expression(b,n->a);size_t alt=ni_emit(b,NI_ZERO,n,0,condition,0,0);
        ni_statement(b,n->first);size_t end=ni_emit(b,NI_JUMP,n,0,0,0,0);
        ni_patch(b,alt,b->plan->count);ni_statement(b,n->second);ni_patch(b,end,b->plan->count);return;
    }
    case YN_WHILE:case YN_FOR:{
        if(n->kind==YN_FOR)ni_statement(b,n->first);
        size_t start=b->plan->count,exit=SIZE_MAX;
        if(n->a){uint16_t c=ni_expression(b,n->a);exit=ni_emit(b,NI_ZERO,n,0,c,0,0);}
        IRLoop loop={0};loop.parent=b->loop;b->loop=&loop;
        ni_statement(b,n->kind==YN_WHILE?n->first:n->second);
        ni_patches(b,loop.continues,b->plan->count);
        if(n->kind==YN_FOR)ni_statement(b,n->third);
        ni_emit(b,NI_JUMP,n,0,0,0,start);if(exit!=SIZE_MAX)ni_patch(b,exit,b->plan->count);
        ni_patches(b,loop.breaks,b->plan->count);b->loop=loop.parent;return;
    }
    case YN_BREAK:case YN_CONTINUE:{
        if(!b->loop){b->plan->failed=true;return;}
        size_t jump=ni_emit(b,NI_JUMP,n,0,0,0,0);
        y_push(b->y,n->kind==YN_BREAK?&b->loop->breaks:&b->loop->continues,(void *)(uintptr_t)(jump+1));return;
    }
    default:b->plan->failed=true;return;
    }
}
/* Remove reads only when every incoming path already established the cached
   slot. A skipped branch must never validate an unexecuted declaration. */
static void ni_compact(Y *y,NumericPlan *p) {
    if(p->symbols.size>64 || !p->count)return;
    uint64_t *known=y_alloc(y,p->count*sizeof(*known));
    for(size_t j=0;j<p->count;++j)known[j]=UINT64_MAX;
    known[0]=0;bool changed;
    do {
        changed=false;
        for(size_t j=0;j<p->count;++j){
            NumericInstruction *i=&p->code[j];uint64_t after=known[j];
            if(i->op==NI_READ || i->op==NI_CHECK)after|=UINT64_C(1)<<i->a;
            if(i->op==NI_INIT || i->op==NI_STORE)after|=UINT64_C(1)<<i->out;
            size_t next[2],count=0;
            if(i->op==NI_JUMP || i->op==NI_ZERO || i->op==NI_NONZERO)next[count++]=i->immediate;
            if(i->op!=NI_JUMP)next[count++]=j+1;
            for(size_t k=0;k<count;++k)if(next[k]<p->count){
                uint64_t value=known[next[k]]&after;
                if(value!=known[next[k]]){known[next[k]]=value;changed=true;}
            }
        }
    }while(changed);
    size_t *map=y_alloc(y,(p->count+1)*sizeof(*map)),count=0;
    for(size_t j=0;j<p->count;++j){
        map[j]=count;NumericInstruction i=p->code[j];
        if(i.op==NI_READ && (known[j]&(UINT64_C(1)<<i.a)))continue;
        p->code[count++]=i;
    }
    map[p->count]=count;p->count=count;
    for(size_t j=0;j<count;++j){
        NumericInstruction *i=&p->code[j];
        if(i->op==NI_JUMP || i->op==NI_ZERO || i->op==NI_NONZERO)i->immediate=map[i->immediate];
    }
}
static void numeric_region_compile(Y *y,YNode *n) {
    if(!n->numeric_region || n->fast_statement==2 ||
       (n->kind!=YN_BLOCK && n->kind!=YN_FOR && n->kind!=YN_WHILE))return;
    YScalarPlan symbols={0};ir_symbols(y,&symbols,n);
    if(symbols.symbols.size>=UINT16_MAX)return;
    NumericPlan *p=y_alloc(y,sizeof(*p));p->symbols=symbols.symbols;p->registers=p->symbols.size;
    NumericBuilder b={y,p,NULL};ni_statement(&b,n);
    if(!p->failed && p->count){ni_compact(y,p);n->region_plan=p;}
}
static YAggregate *ni_storage(Y *y,NumericExecution *e,uint16_t symbol,YLoc loc) {
    if(e->arrays[symbol])return e->arrays[symbol];
    YCell *cell=scalar_cell(y,e->bindings[symbol]->cell,false,loc);
    YAggregate *a=y_cell_aggregate(cell);
    if(!a)y_fail(y,loc,"missing array storage");
    if(!y_storage_alive(a))y_fail(y,loc,"invalidated interior binding");
    return e->arrays[symbol]=a;
}
static bool numeric_region_execute(Y *y,NumericPlan *p) {
    NumericExecution *e=y->current->numeric_execution;
    if(!e){e=y_alloc(y,sizeof(*e));y->current->numeric_execution=e;}
    if(e->capacity<p->registers){
        size_t count=p->registers;
        e->values=y_alloc(y,count*sizeof(*e->values));e->ready=y_alloc(y,count*sizeof(*e->ready));
        e->writable=y_alloc(y,count*sizeof(*e->writable));
        e->bindings=y_alloc(y,count*sizeof(*e->bindings));e->arrays=y_alloc(y,count*sizeof(*e->arrays));
        e->places=y_alloc(y,count*sizeof(*e->places));e->capacity=count;
    }
    memset(e->ready,0,p->symbols.size*sizeof(*e->ready));memset(e->arrays,0,p->symbols.size*sizeof(*e->arrays));
    memset(e->writable,0,p->symbols.size*sizeof(*e->writable));
    for(size_t i=0;i<p->symbols.size;++i){
        YBinding *b=p->symbols.data[i];
        if(y->active && b->scope==y->active->scope)b=y->current->bindings.data[b->slot_index];
        e->bindings[i]=b;
        if(number_type(b->type) && b->cell){
            if(b->cell->alias || b->cell->storage)return false;
            for(size_t j=0;j<i;++j)if(b->cell==e->bindings[j]->cell)return false;
        }
    }
    double *r=e->values;
    for(size_t j=0;j<p->constants.size;++j){NumericConstant *c=p->constants.data[j];r[c->reg]=c->value;}
    for(size_t pc=0;pc<p->count;){
        NumericInstruction *i=&p->code[pc++];YLoc loc=i->site->token.loc;double x,z,result;
        switch(i->op){
        case NI_CONSTANT:r[i->out]=i->constant;break;
        case NI_READ:case NI_CHECK:{
            if(!e->ready[i->a]){r[i->a]=number_get(y,e->bindings[i->a]->cell,loc);e->ready[i->a]=true;}
            if(i->op==NI_CHECK && !e->writable[i->a]){
                scalar_cell(y,e->bindings[i->a]->cell,true,loc);e->writable[i->a]=true;
            }
            break;
        }
        case NI_COPY:r[i->out]=r[i->a];break;
        case NI_CONVERT:r[i->out]=number_convert(y,r[i->a],i->from,i->type,loc);break;
        case NI_NEG:r[i->out]=number_convert(y,-r[i->a],i->type,i->type,loc);break;
        case NI_NOT:r[i->out]=!r[i->a];break;
        case NI_BITNOT:r[i->out]=(double)(i->type->sign?-1-(int64_t)r[i->a]:((INT64_C(1)<<i->type->bits)-1)^(int64_t)r[i->a]);break;
        case NI_BINARY:r[i->out]=number_op(y,i->arithmetic,r[i->a],r[i->b],i->type,loc);break;
        case NI_ADD64:case NI_SUB64:case NI_MUL64:case NI_DIV64:
            x=r[i->a];z=r[i->b];
            if(i->op==NI_DIV64 && z==0)y_fail(y,loc,"division by zero");
            result=i->op==NI_ADD64?x+z:i->op==NI_SUB64?x-z:i->op==NI_MUL64?x*z:x/z;
            if(!isfinite(result))y_fail(y,loc,"non-finite arithmetic result");
            r[i->out]=result==0?0:result;break;
        case NI_INIT:{
            YBinding *b=e->bindings[i->out];YNode *n=i->site;
            if(!b->cell || !b->cell->alive || b->cell->alias){
                b->cell=y_local_cell(y,b,y_default(y,n->type),n->readonly);
                if(y->active)y_push(y,&y->current->owned,b->cell);
            }
            y_cell_number(b->cell,r[i->a]);r[i->out]=r[i->a];e->ready[i->out]=true;break;
        }
        case NI_STORE:
            result=r[i->a]==0?0:r[i->a];y_cell_number(e->bindings[i->out]->cell,result);
            r[i->out]=result;e->ready[i->out]=true;break;
        case NI_BASE:e->places[i->out]=(NumericPlace){ni_storage(y,e,i->a,loc),0};break;
        case NI_INDEX:{
            NumericPlace *at=&e->places[i->out];YAggregate *a=at->array;
            int64_t index=(int64_t)r[i->a],length=a->shape[i->immediate];
            if(index<0)index+=length;
            if(index<0 || index>=length)y_fail(y,loc,"array index out of bounds");
            at->index+=(size_t)index*(a->rank==1?1:a->strides[i->immediate]);break;
        }
        case NI_GET:{
            NumericPlace at=e->places[i->a];r[i->out]=i->type->kind==Y_FLOAT?y_item_real(at.array,at.index):(double)y_item_integer(at.array,at.index);break;
        }
        case NI_PUT:{NumericPlace at=e->places[i->out];y_item_number_set(at.array,at.index,r[i->a]==0?0:r[i->a]);break;}
        case NI_LENGTH:r[i->out]=(double)ni_storage(y,e,i->a,loc)->size;break;
        case NI_MATH:{
            YNode *n=i->site;if(y->depth++>=256)y_fail(y,loc,"call stack exhausted");
            Y1Status status=n->number_unary?n->number_unary(y_runtime(y),r[i->a],&result):n->number_binary(y_runtime(y),r[i->a],r[i->b],&result);
            y_runtime_check(y,status,loc);--y->depth;r[i->out]=result;break;
        }
        case NI_JUMP:pc=i->immediate;break;
        case NI_ZERO:if(!r[i->a])pc=i->immediate;break;
        case NI_NONZERO:if(r[i->a])pc=i->immediate;break;
        default:y_fail(y,loc,"invalid numeric instruction");
        }
    }
    return true;
}
#endif
