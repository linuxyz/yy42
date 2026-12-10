/* Register IR for checked, call-free numeric regions. General AST execution
   remains the path for ownership effects, reference returns and finite budgets. */
#include "scalar_plan.h"

typedef struct IRLoop { struct IRLoop *parent; YVec breaks, continues; } IRLoop;
typedef struct { Y *y; YScalarPlan *plan; IRLoop *loop; } IRBuilder;
static void ir_symbols(Y *y,YScalarPlan *p,YNode *n) {
    if(!n) return;
    if((n->kind==YN_NAME || n->kind==YN_VARIABLE) && n->binding) {
        YBinding *binding=n->binding;
        bool found=binding->is_type || binding->functions.size;
        for(size_t i=0;!found && i<p->symbols.size;++i) found=p->symbols.data[i]==binding;
        if(!found) y_push(y,&p->symbols,binding);
    }
    ir_symbols(y,p,n->a);ir_symbols(y,p,n->b);ir_symbols(y,p,n->c);
    ir_symbols(y,p,n->first);ir_symbols(y,p,n->second);ir_symbols(y,p,n->third);
    YVec vectors[]={n->body,n->left,n->right};
    for(size_t v=0;v<sizeof(vectors)/sizeof(*vectors);++v)
        for(size_t i=0;i<vectors[v].size;++i) ir_symbols(y,p,vectors[v].data[i]);
}
static uint16_t ir_symbol(IRBuilder *b,YNode *n) {
    for(size_t i=0;i<b->plan->symbols.size;++i) if(b->plan->symbols.data[i]==n->binding) return (uint16_t)i;
    b->plan->failed=true;return 0;
}
static uint16_t ir_temp(IRBuilder *b) {
    if(b->plan->registers>=UINT16_MAX){b->plan->failed=true;return 0;}
    return (uint16_t)b->plan->registers++;
}
static size_t ir_emit(IRBuilder *b,unsigned char op,YNode *site,uint16_t out,uint16_t a,uint16_t c,int64_t imm) {
    YScalarPlan *p=b->plan;
    if(p->failed || p->count>=100000){p->failed=true;return 0;}
    if(p->count==p->capacity) {
        size_t capacity=p->capacity?p->capacity*2:64;
        YScalarInstruction *code=y_alloc(b->y,capacity*sizeof(*code));
        if(p->count)memcpy(code,p->code,p->count*sizeof(*code));p->code=code;p->capacity=capacity;
    }
    size_t at=p->count++;p->code[at]=(YScalarInstruction){op,0,out,a,c,imm,site};return at;
}
static void ir_patch(IRBuilder *b,size_t at,size_t target){if(!b->plan->failed)b->plan->code[at].immediate=(int64_t)target;}
static void ir_patches(IRBuilder *b,YVec patches,size_t target) {
    for(size_t i=0;i<patches.size;++i)ir_patch(b,(size_t)(uintptr_t)patches.data[i]-1,target);
}
static uint16_t ir_constant(IRBuilder *b,int64_t value) {
    for(size_t i=0;i<b->plan->constants.size;++i){YScalarConstant *c=b->plan->constants.data[i];if(c->value==value)return c->reg;}
    YScalarConstant *constant=y_alloc(b->y,sizeof(*constant));constant->reg=ir_temp(b);constant->value=value;
    y_push(b->y,&b->plan->constants,constant);return constant->reg;
}
static uint16_t ir_expression(IRBuilder *,YNode *);
static uint16_t ir_array(IRBuilder *b,YNode *n,bool location) {
    uint16_t out=ir_temp(b),symbol=ir_symbol(b,n->a),index=0;
    if(!n->fixed_index && n->body.size!=1) {
        uint16_t pointer=location?out:ir_temp(b);
        ir_emit(b,IR_LOCATE_SLOW,n,pointer,0,0,0);
        if(!location)ir_emit(b,IR_LOAD_LOCATION,n,out,pointer,0,0);
        return out;
    }
    if(!n->fixed_index) {
        YNode *subscript=n->body.data[0];
        if(subscript->kind!=YN_LITERAL) ir_emit(b,IR_BASE,n,0,0,0,symbol);
        index=ir_expression(b,subscript);
    }
    ir_emit(b,location?IR_LOCATE:IR_GET,n,out,index,0,symbol);return out;
}
static uint16_t ir_expression(IRBuilder *b,YNode *n) {
    switch(n->kind) {
    case YN_LITERAL:return ir_constant(b,n->type->kind==Y_BOOL?n->fast_opcode:narrow_value(n->literal_value));
    case YN_NAME:{uint16_t symbol=ir_symbol(b,n);ir_emit(b,IR_READ_SYMBOL,n,0,symbol,0,0);return symbol;}
    case YN_INDEX:return ir_array(b,n,false);
    case YN_MEMBER:{uint16_t out=ir_temp(b);ir_emit(b,IR_LENGTH,n,out,0,0,ir_symbol(b,n->a));return out;}
    case YN_CALL:{uint16_t input=ir_expression(b,n->body.data[0]),out=ir_temp(b);ir_emit(b,IR_CAST,n,out,input,0,0);return out;}
    case YN_UNARY:{
        uint16_t input=ir_expression(b,n->a);
        unsigned char op=n->op[0]=='-'?IR_NEG:n->op[0]=='!'?IR_NOT:n->op[0]=='~'?IR_BITNOT:IR_MOVE;
        if(op==IR_MOVE)return input;
        uint16_t out=ir_temp(b);ir_emit(b,op,n,out,input,0,0);return out;
    }
    case YN_CONDITIONAL:{
        uint16_t condition=ir_expression(b,n->a),out=ir_temp(b);
        size_t alternate=ir_emit(b,IR_ZERO,n,0,condition,0,0);
        uint16_t yes=ir_expression(b,n->b);ir_emit(b,IR_MOVE,n,out,yes,0,0);
        size_t end=ir_emit(b,IR_JUMP,n,0,0,0,0);ir_patch(b,alternate,b->plan->count);
        uint16_t no=ir_expression(b,n->c);ir_emit(b,IR_MOVE,n,out,no,0,0);ir_patch(b,end,b->plan->count);return out;
    }
    case YN_BINARY:{
        uint16_t left=ir_expression(b,n->a),out=ir_temp(b);
        if(n->fast_opcode==FS_LAND || n->fast_opcode==FS_LOR) {
            ir_emit(b,IR_MOVE,n,out,left,0,0);
            size_t end=ir_emit(b,n->fast_opcode==FS_LAND?IR_ZERO:IR_NONZERO,n,0,left,0,0);
            uint16_t right=ir_expression(b,n->b);ir_emit(b,IR_MOVE,n,out,right,0,0);ir_patch(b,end,b->plan->count);
        } else {
            uint16_t right=ir_expression(b,n->b);
            size_t instruction=ir_emit(b,IR_BINARY,n,out,left,right,0);
            if(!b->plan->failed)b->plan->code[instruction].arithmetic=n->fast_opcode;
        }
        return out;
    }
    default:b->plan->failed=true;return 0;
    }
}
static void ir_statement(IRBuilder *b,YNode *n) {
    if(!n || b->plan->failed)return;
    switch(n->kind) {
    case YN_EMPTY:return;
    case YN_BLOCK:for(size_t i=0;i<n->body.size;++i)ir_statement(b,n->body.data[i]);return;
    case YN_VARIABLE:{
        uint16_t symbol=ir_symbol(b,n);
        if(n->type->kind==Y_ARRAY)ir_emit(b,IR_INIT_ARRAY,n,symbol,0,0,0);
        else {uint16_t value=n->a?ir_expression(b,n->a):ir_constant(b,0);ir_emit(b,IR_INIT,n,symbol,value,0,0);}
        return;
    }
    case YN_ASSIGN:{
        YNode *target=n->left.data[0];bool named=target->kind==YN_NAME;
        uint16_t place=named?ir_symbol(b,target):ir_array(b,target,true),old=place;
        if(named)ir_emit(b,IR_CHECK,n,0,place,0,0);
        else if(n->fast_opcode){old=ir_temp(b);ir_emit(b,IR_LOAD_LOCATION,n,old,place,0,0);}
        uint16_t value=ir_expression(b,n->right.data[0]);
        if(n->fast_opcode) {
            uint16_t result=ir_temp(b);size_t instruction=ir_emit(b,IR_BINARY,target,result,old,value,0);
            if(!b->plan->failed)b->plan->code[instruction].arithmetic=n->fast_opcode;value=result;
        }
        ir_emit(b,named?IR_STORE:IR_STORE_LOCATION,n,place,value,0,0);return;
    }
    case YN_IF:{
        uint16_t condition=ir_expression(b,n->a);size_t alternate=ir_emit(b,IR_ZERO,n,0,condition,0,0);
        ir_statement(b,n->first);size_t end=ir_emit(b,IR_JUMP,n,0,0,0,0);
        ir_patch(b,alternate,b->plan->count);ir_statement(b,n->second);ir_patch(b,end,b->plan->count);return;
    }
    case YN_WHILE:case YN_FOR:{
        if(n->kind==YN_FOR)ir_statement(b,n->first);
        size_t start=b->plan->count,exit=SIZE_MAX;
        if(n->a){uint16_t condition=ir_expression(b,n->a);exit=ir_emit(b,IR_ZERO,n,0,condition,0,0);}
        IRLoop loop={0};loop.parent=b->loop;b->loop=&loop;
        ir_statement(b,n->kind==YN_WHILE?n->first:n->second);
        ir_patches(b,loop.continues,b->plan->count);
        if(n->kind==YN_FOR)ir_statement(b,n->third);
        ir_emit(b,IR_JUMP,n,0,0,0,(int64_t)start);
        if(exit!=SIZE_MAX)ir_patch(b,exit,b->plan->count);
        ir_patches(b,loop.breaks,b->plan->count);b->loop=loop.parent;return;
    }
    case YN_BREAK:case YN_CONTINUE:{
        if(!b->loop){b->plan->failed=true;return;}
        size_t jump=ir_emit(b,IR_JUMP,n,0,0,0,0);
        y_push(b->y,n->kind==YN_BREAK?&b->loop->breaks:&b->loop->continues,(void *)(uintptr_t)(jump+1));return;
    }
    case YN_RETURN:{
        size_t offset=b->plan->returns.size;
        if(n->right.size>=UINT16_MAX){b->plan->failed=true;return;}
        for(size_t i=0;i<n->right.size;++i)y_push(b->y,&b->plan->returns,(void *)(uintptr_t)(ir_expression(b,n->right.data[i])+1));
        ir_emit(b,IR_RETURN,n,(uint16_t)n->right.size,0,0,(int64_t)offset);return;
    }
    default:b->plan->failed=true;return;
    }
}
/* Definite initialization across the instruction CFG removes repeated reads
   without moving a possible failure ahead of the expression that causes it. */
static void ir_compact(Y *y,YScalarPlan *p) {
    if(p->failed || p->symbols.size>64 || !p->count)return;
    uint64_t *known=y_alloc(y,p->count*sizeof(*known));
    for(size_t i=0;i<p->count;++i)known[i]=UINT64_MAX;
    known[0]=0;bool changed;
    do {
        changed=false;
        for(size_t i=0;i<p->count;++i) {
            YScalarInstruction *op=&p->code[i];uint64_t after=known[i];
            if(op->op==IR_READ_SYMBOL || op->op==IR_CHECK)after|=UINT64_C(1)<<op->a;
            if(op->op==IR_INIT || op->op==IR_INIT_ARRAY)after|=UINT64_C(1)<<op->out;
            size_t successors[2],count=0;
            if(op->op==IR_JUMP || op->op==IR_ZERO || op->op==IR_NONZERO)successors[count++]=(size_t)op->immediate;
            if(op->op!=IR_JUMP && op->op!=IR_RETURN)successors[count++]=i+1;
            for(size_t j=0;j<count;++j)if(successors[j]<p->count) {
                size_t next=successors[j];uint64_t value=known[next]&after;
                if(value!=known[next]){known[next]=value;changed=true;}
            }
        }
    } while(changed);
    size_t *map=y_alloc(y,(p->count+1)*sizeof(*map));size_t count=0;
    for(size_t i=0;i<p->count;++i) {
        map[i]=count;YScalarInstruction op=p->code[i];
        if(op.op==IR_READ_SYMBOL && (known[i]&(UINT64_C(1)<<op.a)))continue;
        p->code[count++]=op;
    }
    map[p->count]=count;p->count=count;
    for(size_t i=0;i<count;++i) {
        YScalarInstruction *op=&p->code[i];
        if(op->op==IR_JUMP || op->op==IR_ZERO || op->op==IR_NONZERO)op->immediate=(int64_t)map[op->immediate];
    }
}
static void ir_storage_plan(Y*y,YScalarPlan*p) {
    p->private_scalars=y_alloc(y,p->symbols.size*sizeof(*p->private_scalars));
    p->packed_sizes=y_alloc(y,p->symbols.size*sizeof(*p->packed_sizes));
    for(size_t i=0;i<p->count;++i) {
        YScalarInstruction*op=&p->code[i];
        if(op->op==IR_INIT)p->private_scalars[op->out]=true;
        if(op->op!=IR_INIT_ARRAY||p->packed_sizes[op->out])continue;
        YType*t=((YBinding*)p->symbols.data[op->out])->type;
        if(!t||t->kind!=Y_ARRAY||t->rank!=1||!t->shape||t->shape[0]<=0||!scalar_type(t->element))continue;
        size_t size=(size_t)t->shape[0];if(size>4096||p->packed_total>4096-size)continue;
        p->packed_sizes[op->out]=size;p->packed_total+=size;
    }
}
static void scalar_compile(Y *y,YNode *node) {
    if(node->fast_statement!=2 || (node->kind!=YN_BLOCK && node->kind!=YN_WHILE && node->kind!=YN_FOR))return;
    YScalarPlan *plan=y_alloc(y,sizeof(*plan));ir_symbols(y,plan,node);
    if(plan->symbols.size>=UINT16_MAX)return;
    plan->registers=plan->symbols.size;IRBuilder builder={y,plan,NULL};ir_statement(&builder,node);
    if(!plan->failed){ir_compact(y,plan);ir_storage_plan(y,plan);node->scalar_plan=plan;}
}
typedef YCScalar IRContext;
static void ir_pack_flush(YCPacked *packed) {
    if(!packed->storage)return;
    for(size_t i=0;i<packed->size;++i) {
        y_item_integer_set(packed->storage,i,packed->values[i]);
    }
}
static void ir_flush(IRContext *c) {
    for(size_t i=0;i<c->number_count;++i) {
        YCNumber*number=&c->numbers[i];YCell*cell=number->cell;if(!cell)continue;
        int64_t value=*number->value;cell->scalar=value;
        y_cell_scalar(cell,value);
    }
    for(size_t i=0;i<c->packed_count;++i)ir_pack_flush(&c->packed[i]);
    for(size_t i=0;i<c->dirty->size;++i) {
        YCell *cell=c->dirty->data[i];int64_t value=cell->scalar;
        if(cell->alive) {
            y_cell_scalar(cell,value);
        }
        cell->scalar_dirty=false;
    }
    c->dirty->size=0;
}
void y_flush_scalar(Y *y) {
    IRContext *context=y->scalar_context;
    while(context){ir_flush(context);context=context->parent;}
    y->scalar_context=NULL;
}
static void ir_write(IRContext *c,YCell *cell,int64_t value,YLoc loc,bool initializing) {
    cell=scalar_cell(c->y,cell,!initializing,loc);
    if(cell->storage){y_cell_scalar(cell,value);return;}
    if(!cell->scalar_dirty){y_push(c->y,c->dirty,cell);cell->scalar_dirty=true;}
    cell->scalar=value;
}
static int64_t ir_value(IRContext *c,uint16_t reg,YLoc loc) {
    if(reg<c->plan->symbols.size && (!c->cells[reg] || !c->cells[reg]->alive))
        y_fail(c->y,loc,"invalidated interior binding");
    return c->values[reg];
}
static YAggregate *ir_storage(IRContext *c,uint16_t symbol,YNode *site) {
    if(!c->arrays[symbol]) {
        YNode name={0};name.kind=YN_NAME;name.binding=c->plan->symbols.data[symbol];
        c->arrays[symbol]=scalar_array(c->y,&name,site->token.loc);
    }
    return c->arrays[symbol];
}
static void ir_initialize(IRContext *c,YScalarInstruction *instruction) {
    YNode *site=instruction->site;uint16_t symbol=instruction->out;YValue value={0};value.type=site->type;
    if(instruction->op==IR_INIT_ARRAY)value=y_default(c->y,site->type);
    else {
        int64_t number=scalar_checked(c->y,c->values[instruction->a],site->type,site->token.loc);
        if(site->type->kind==Y_BOOL)value.boolean=number!=0;
        else {value.integer.words[0]=(uint32_t)(number<0?-number:number);value.integer.negative=number<0;}
    }
    YBinding *binding=c->bindings[symbol];
    if(site->type->kind!=Y_ARRAY && binding->cell && binding->cell->alive && !binding->cell->alias) {
        ir_write(c,binding->cell,site->type->kind==Y_BOOL?value.boolean:narrow_value(&value),site->token.loc,true);
    } else {binding->cell=y_local_cell(c->y,binding,value,site->readonly);if(c->y->active)y_push(c->y,&c->y->current->owned,binding->cell);}
    c->cells[symbol]=binding->cell;c->values[symbol]=binding->cell->scalar;
    c->arrays[symbol]=value.aggregate;binding->scalar_array=value.aggregate;binding->scalar_epoch=c->y->scalar_epoch;
}
static void ir_begin(Y *y,YScalarPlan *plan,IRContext *c) {
    YEnv *frame=y->current;
    if(frame->scalar_capacity<plan->registers) {
        size_t n=plan->registers;
        frame->scalar_values=y_alloc(y,n*sizeof(*frame->scalar_values));
        frame->scalar_cells=y_alloc(y,n*sizeof(*frame->scalar_cells));
        frame->scalar_locations=y_alloc(y,n*sizeof(*frame->scalar_locations));
        frame->scalar_bindings=y_alloc(y,n*sizeof(*frame->scalar_bindings));
        frame->scalar_arrays=y_alloc(y,n*sizeof(*frame->scalar_arrays));frame->scalar_capacity=n;
    }
    *c=(IRContext){y,plan,frame->scalar_values,frame->scalar_cells,frame->scalar_locations,frame->scalar_bindings,frame->scalar_arrays,&frame->scalar_dirty,y->scalar_context,NULL,0,NULL,0};
    c->dirty->size=0;y->scalar_context=c;
    for(size_t i=0;i<plan->symbols.size;++i) {
        YBinding *binding=plan->symbols.data[i];
        if(y->active && binding->scope==y->active->scope)binding=y->current->bindings.data[binding->slot_index];
        c->bindings[i]=binding;c->cells[i]=binding->cell;c->arrays[i]=NULL;
        c->values[i]=binding->cell?binding->cell->scalar:0;
    }
    for(size_t i=0;i<plan->constants.size;++i){YScalarConstant *constant=plan->constants.data[i];c->values[constant->reg]=constant->value;}
}
/* A dedicated execution frame isolates the register loop from AST temporaries. */
#if defined(__GNUC__) || defined(__clang__)
__attribute__((noinline))
#endif
static void scalar_run_plan(Y *y,YScalarPlan *plan,YFlow *result) {
    IRContext context;IRContext *c=&context;ir_begin(y,plan,c);
    YEnv*frame=y->current;
    if(frame->scalar_storage_capacity<plan->registers) {
        size_t count=plan->registers;
        frame->scalar_packed=y_alloc(y,count*sizeof(*frame->scalar_packed));
        frame->scalar_numbers=y_alloc(y,count*sizeof(*frame->scalar_numbers));
        frame->scalar_dense_locations=y_alloc(y,count*sizeof(*frame->scalar_dense_locations));
        frame->scalar_storage_capacity=count;
    }
    if(frame->scalar_dense_capacity<plan->packed_total){frame->scalar_dense=y_alloc(y,plan->packed_total*sizeof(*frame->scalar_dense));frame->scalar_dense_capacity=plan->packed_total;}
    c->packed=frame->scalar_packed;c->packed_count=plan->symbols.size;
    c->numbers=frame->scalar_numbers;c->number_count=plan->symbols.size;
    if(plan->registers){memset(c->packed,0,plan->registers*sizeof(*c->packed));memset(c->numbers,0,plan->registers*sizeof(*c->numbers));
        memset(frame->scalar_dense_locations,0,plan->registers*sizeof(*frame->scalar_dense_locations));}
    size_t offset=0;
    for(size_t i=0;i<plan->symbols.size;++i) {
        if(plan->private_scalars[i])c->numbers[i].value=&c->values[i];
        if(plan->packed_sizes[i]){c->packed[i].values=frame->scalar_dense+offset;offset+=plan->packed_sizes[i];}
    }
    for(size_t pc=0;pc<plan->count;) {
        YScalarInstruction *instruction=&plan->code[pc++];YNode *site=instruction->site;YLoc loc=site->token.loc;
        uint16_t out=instruction->out,a=instruction->a,b=instruction->b;
        switch(instruction->op) {
        case IR_READ_SYMBOL:if(!c->numbers[a].cell)ir_value(c,a,loc);break;
        case IR_MOVE:c->values[out]=c->values[a];break;
        case IR_BINARY:c->values[out]=scalar_operation(y,instruction->arithmetic,c->values[a],c->values[b],site->type,loc);break;
        case IR_NEG:c->values[out]=scalar_checked(y,-c->values[a],site->type,loc);break;
        case IR_NOT:c->values[out]=!c->values[a];break;
        case IR_BITNOT:{int64_t x=c->values[a];c->values[out]=site->type->sign?-1-x:((INT64_C(1)<<site->type->bits)-1)^x;break;}
        case IR_CAST:c->values[out]=scalar_checked(y,c->values[a],site->type,loc);break;
        case IR_CHECK:if(!c->numbers[a].cell)scalar_cell(y,c->cells[a],true,loc);break;
        case IR_INIT:
            if(c->numbers[out].cell)c->values[out]=scalar_checked(y,c->values[a],site->type,loc);
            else {ir_initialize(c,instruction);c->numbers[out].cell=c->cells[out];}break;
        case IR_INIT_ARRAY:
            if(plan->packed_sizes[out])ir_pack_flush(&c->packed[out]);
            ir_initialize(c,instruction);
            if(plan->packed_sizes[out]){YCPacked*p=&c->packed[out];p->storage=c->arrays[out];p->size=plan->packed_sizes[out];memset(p->values,0,p->size*sizeof(*p->values));}break;
        case IR_STORE:{int64_t value=scalar_checked(y,c->values[a],((YNode *)site->left.data[0])->type,loc);if(!c->numbers[out].cell)ir_write(c,c->cells[out],value,loc,false);c->values[out]=value;break;}
        case IR_BASE:ir_storage(c,(uint16_t)instruction->immediate,site);break;
        case IR_GET:case IR_LOCATE:{
            YAggregate *array=ir_storage(c,(uint16_t)instruction->immediate,site);size_t offset=site->fixed_offset;
            if(!site->fixed_index){int64_t index=c->values[a],length=array->shape[0];if(index<0)index+=length;
                if(index<0 || index>=length)y_fail(y,loc,"array index out of bounds");offset=(size_t)index;}
            uint16_t symbol=(uint16_t)instruction->immediate;
            if(plan->packed_sizes[symbol]) {
                YCPacked*p=&c->packed[symbol];
                if(!p->storage){for(size_t i=0;i<array->size;++i)p->values[i]=y_item_integer(array,i);p->size=array->size;p->storage=array;}
                if(instruction->op==IR_GET)c->values[out]=p->values[offset];else frame->scalar_dense_locations[out]=&p->values[offset];
            } else if(instruction->op==IR_GET){
                c->values[out]=y_item_integer(array,offset);
            } else {
                c->locations[out]=y_item(y,array,offset);
                frame->scalar_dense_locations[out]=NULL;
            }
            break;
        }
        /* The general multidimensional locator evaluates index trees through
           language cells. Materialize current registers before that boundary. */
        case IR_LOCATE_SLOW:ir_flush(c);c->locations[out]=scalar_element(y,site);frame->scalar_dense_locations[out]=NULL;break;
        case IR_LOAD_LOCATION:c->values[out]=frame->scalar_dense_locations[a]?*frame->scalar_dense_locations[a]:scalar_read(y,c->locations[a],loc);break;
        case IR_STORE_LOCATION:{int64_t value=scalar_checked(y,c->values[a],((YNode *)site->left.data[0])->type,loc);if(frame->scalar_dense_locations[out])*frame->scalar_dense_locations[out]=value;else ir_write(c,c->locations[out],value,loc,false);break;}
        case IR_LENGTH:c->values[out]=(int64_t)ir_storage(c,(uint16_t)instruction->immediate,site)->size;break;
        case IR_JUMP:pc=(size_t)instruction->immediate;break;
        case IR_ZERO:if(!c->values[a])pc=(size_t)instruction->immediate;break;
        case IR_NONZERO:if(c->values[a])pc=(size_t)instruction->immediate;break;
        case IR_RETURN:
            for(size_t i=0;i<instruction->out;++i) {
                uint16_t reg=(uint16_t)((uintptr_t)plan->returns.data[(size_t)instruction->immediate+i]-1);
                int64_t number=c->values[reg];YNode *expression=site->right.data[i];YValue value={0};value.type=expression->type;
                if(expression->type->kind==Y_BOOL)value.boolean=number!=0;
                else {value.integer.words[0]=(uint32_t)(number<0?-number:number);value.integer.negative=number<0;}
                y_flow_append(y,result,value);
            }
            result->flow=1;ir_flush(c);y->scalar_context=c->parent;return;
        default:y_fail(y,loc,"invalid scalar IR instruction");
        }
    }
    ir_flush(c);y->scalar_context=c->parent;
}
