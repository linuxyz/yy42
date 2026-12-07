// Private checked scalar execution; included by vm.c after its shared helpers.
#ifdef Y1_AOT_ONLY
#define SCALAR_CHECK(y,flag) (((y)->native_checks & (flag)) != 0)
#else
#define SCALAR_CHECK(y,flag) true
#endif
/* A checked scalar tree evaluates in machine registers. It admits no calls or
   user conversions, so reads cannot mutate or invalidate another operand. */
enum { FS_NONE, FS_ADD, FS_SUB, FS_MUL, FS_DIV, FS_MOD, FS_SHL, FS_SHR,
       FS_AND, FS_OR, FS_XOR, FS_EQ, FS_NE, FS_LT, FS_LE, FS_GT, FS_GE, FS_LAND, FS_LOR };
static unsigned char scalar_opcode(const char *op) {
    static const char *names[] = {"", "+", "-", "*", "/", "%", "<<", ">>", "&", "|", "^",
                                  "==", "!=", "<", "<=", ">", ">=", "&&", "||"};
    for (unsigned char i = 1; i < sizeof(names)/sizeof(*names); ++i)
        if (!strcmp(op, names[i])) return i;
    return FS_NONE;
}
static bool scalar_type(YType *type) {
    return type && (type->kind == Y_BOOL || (type->kind == Y_INT && type->bits <= 32));
}
static bool scalar_name(YNode *node) {
    if (!node || node->kind != YN_NAME || node->name[0] == '$' || !node->binding) return false;
    YBinding *bound = node->binding;
    return !bound->scope->owner;
}
static bool scalar_tree(Y *y, YNode *node) {
    if (!node || !scalar_type(node->type)) return false;
    if (node->fast_mode) return node->fast_mode == 2;
    bool eligible = false;
    switch (node->kind) {
    case YN_LITERAL:
        eligible = node->token.kind == YT_NUMBER || node->type->kind == Y_BOOL;
        if (eligible && node->token.kind == YT_NUMBER && !node->literal_value) {
            node->literal_value = y_alloc(y, sizeof(*node->literal_value));
            *node->literal_value = y_number(y, node->token);
        }
        node->fast_opcode = node->type->kind == Y_BOOL && !strcmp(node->token.text.data, "true");
        break;
    case YN_NAME: eligible = scalar_name(node); break;
    case YN_INDEX:
        eligible = scalar_name(node->a) && node->a->type->kind == Y_ARRAY &&
                   node->body.size == node->a->type->rank;
        for (size_t i = 0; eligible && i < node->body.size; ++i)
            eligible = scalar_tree(y, node->body.data[i]);
        if(eligible && node->a->type->strides) {
            node->fixed_index=true;node->fixed_offset=0;
            for(size_t i=0;i<node->body.size;++i) {
                YNode *index=node->body.data[i];
                if(index->kind!=YN_LITERAL || index->token.kind!=YT_NUMBER || !index->literal_value){node->fixed_index=false;break;}
                int64_t value=narrow_value(index->literal_value),length=node->a->type->shape[i];
                if(value<0) value+=length;
                if(value<0 || value>=length){node->fixed_index=false;break;}
                node->fixed_offset+=(size_t)value*node->a->type->strides[i];
            }
        }
        break;
    case YN_MEMBER:
        eligible = !strcmp(node->name,"len") && scalar_name(node->a) && node->a->type->kind == Y_ARRAY;
        break;
    case YN_UNARY: eligible = scalar_tree(y, node->a); break;
    case YN_BINARY:
        node->fast_opcode = scalar_opcode(node->op);
        eligible = !node->rhs_field && node->fast_opcode && scalar_tree(y,node->a) && scalar_tree(y,node->b);
        break;
    case YN_CONDITIONAL:
        eligible = scalar_tree(y,node->a) && scalar_tree(y,node->b) && scalar_tree(y,node->c); break;
    case YN_CALL:
        eligible = node->op && !strcmp(node->op,"cast") && node->type->kind == Y_INT &&
                   ((YNode *)node->body.data[0])->type->kind == Y_INT && scalar_tree(y,node->body.data[0]);
        break;
    default: break;
    }
    node->fast_mode = eligible ? 2 : 1;
    return eligible;
}
static int64_t scalar_checked(Y *y, int64_t value, YType *type, YLoc loc) {
    if (type->kind == Y_BOOL) return value != 0;
    if(!SCALAR_CHECK(y,1u))return value;
    int64_t maximum = (INT64_C(1) << (type->bits - (type->sign ? 1 : 0))) - 1;
    int64_t minimum = type->sign ? -(INT64_C(1) << (type->bits - 1)) : 0;
    if (value < minimum || value > maximum)
        y_fail(y,loc,"integer overflow or conversion outside target range");
    return value;
}
static int64_t scalar_operation(Y *y, unsigned char opcode, int64_t x, int64_t z, YType *type, YLoc loc) {
    int64_t result = 0;
    switch (opcode) {
    case FS_ADD: result=x+z; break;
    case FS_SUB: result=x-z; break;
    case FS_MUL:
        if(SCALAR_CHECK(y,1u) && x>0 && z>0 && z>INT64_MAX/x) y_fail(y,loc,"integer overflow or conversion outside target range");
        result=x*z; break;
    case FS_DIV: case FS_MOD:
        if(SCALAR_CHECK(y,2u) && !z) y_fail(y,loc,"division by zero");
        result=opcode==FS_DIV?x/z:x%z; break;
    case FS_SHL: case FS_SHR: {
        if(SCALAR_CHECK(y,4u) && (z<0 || z>=type->bits)) y_fail(y,loc,"invalid shift count");
        if(SCALAR_CHECK(y,4u) && opcode==FS_SHL && x<0) y_fail(y,loc,"left shift requires nonnegative value");
        int64_t factor=INT64_C(1)<<(unsigned)z;
        result=opcode==FS_SHL?x*factor:x>=0?x/factor:-((-x+factor-1)/factor); break;
    }
    case FS_AND: case FS_OR: case FS_XOR: {
        uint64_t a=(uint64_t)x,b=(uint64_t)z;
        uint64_t bits=opcode==FS_AND?a&b:opcode==FS_OR?a|b:a^b;
        result=bits<=INT64_MAX?(int64_t)bits:-1-(int64_t)(UINT64_MAX-bits); break;
    }
    case FS_EQ:return x==z; case FS_NE:return x!=z;
    case FS_LT:return x<z; case FS_LE:return x<=z; case FS_GT:return x>z; case FS_GE:return x>=z;
    default: y_fail(y,loc,"invalid scalar opcode");
    }
    return scalar_checked(y,result,type,loc);
}
static YCell *scalar_cell(Y *y, YCell *cell, bool write, YLoc loc) {
    for (;;) {
        if(SCALAR_CHECK(y,64u) && (!cell || !cell->alive)) y_fail(y,loc,"invalidated interior binding");
        if(write && cell->readonly) y_fail(y,loc,"write through const binding");
        if(!cell->alias) return cell;
        cell=cell->alias;
    }
}
static inline YBinding *scalar_binding(Y *y,YNode *node) {
    YBinding *resolved=node->binding;
    return y->active && resolved->scope==y->active->scope?
        y->current->bindings.data[resolved->slot_index]:resolved;
}
static int64_t scalar_read(Y *y, YCell *cell, YLoc loc) {
    cell=scalar_cell(y,cell,false,loc);
    return cell->scalar;
}
static int64_t scalar_eval(Y *, YNode *);
static YAggregate *scalar_array(Y *y,YNode *name,YLoc loc) {
    YBinding *bound=scalar_binding(y,name);
    if(y->scalar_running && bound->scalar_epoch==y->scalar_epoch && bound->scalar_array) return bound->scalar_array;
    YCell *cell=scalar_cell(y,bound->cell,false,loc);
    YAggregate *array=cell->value.aggregate;
    if(!array) y_fail(y,loc,"missing array storage");
    if(array->storage_dead || (array->borrow_source && array->borrow_source->storage_dead))
        y_fail(y,loc,"invalidated interior binding");
    if(array->borrow_source) for(size_t i=0;i<array->size;++i)
        if(!array->items[i]->alive) y_fail(y,loc,"invalidated interior binding");
    if(y->scalar_running){bound->scalar_array=array;bound->scalar_epoch=y->scalar_epoch;}
    return array;
}
static YCell *scalar_element(Y *y,YNode *node) {
    YLoc loc=node->token.loc;YAggregate *array=scalar_array(y,node->a,loc);
    if(node->fixed_index) return array->items[node->fixed_offset];
    if(node->body.size==1) {
        int64_t index=scalar_eval(y,node->body.data[0]),length=array->shape[0];
        if(index<0) index+=length;
        if(index<0 || index>=length) y_fail(y,loc,"array index out of bounds");
        return array->items[(size_t)index];
    }
    size_t offset=0,stride=array->size;
    for(size_t i=0;i<node->body.size;++i) {
        int64_t index=scalar_eval(y,node->body.data[i]),length=array->shape[i];
        if(index<0) index+=length;
        if(index<0 || index>=length) y_fail(y,loc,"array index out of bounds");
        stride=node->a->type->strides?node->a->type->strides[i]:i+1==array->rank?1:length?stride/(size_t)length:0;
        offset+=(size_t)index*stride;
    }
    return array->items[offset];
}
static int64_t scalar_eval(Y *y,YNode *node) {
    YLoc loc=node->token.loc;
    switch(node->kind) {
    case YN_LITERAL:return node->type->kind==Y_BOOL?node->fast_opcode:narrow_value(node->literal_value);
    case YN_NAME:return scalar_read(y,scalar_binding(y,node)->cell,loc);
    case YN_INDEX:return scalar_element(y,node)->scalar;
    case YN_MEMBER:return (int64_t)scalar_array(y,node->a,loc)->size;
    case YN_CALL:return scalar_checked(y,scalar_eval(y,node->body.data[0]),node->type,loc);
    case YN_CONDITIONAL:return scalar_checked(y,scalar_eval(y,scalar_eval(y,node->a)?node->b:node->c),node->type,loc);
    case YN_UNARY: {
        int64_t x=scalar_eval(y,node->a);
        if(node->op[0]=='!') return !x;
        if(node->op[0]=='-') return scalar_checked(y,-x,node->type,loc);
        if(node->op[0]=='~') return node->type->sign?-1-x:((INT64_C(1)<<node->type->bits)-1)^x;
        return x;
    }
    case YN_BINARY: {
        int64_t x=scalar_eval(y,node->a);
        if(node->fast_opcode==FS_LAND) return x && scalar_eval(y,node->b);
        if(node->fast_opcode==FS_LOR) return x || scalar_eval(y,node->b);
        return scalar_operation(y,node->fast_opcode,x,scalar_eval(y,node->b),node->type,loc);
    }
    default:y_fail(y,loc,"invalid scalar expression");
    }
}
static void scalar_store_valid(Y *y,YCell *cell,int64_t value,YLoc loc) {
    cell=scalar_cell(y,cell,true,loc);cell->scalar=value;
    if(cell->value.type->kind==Y_BOOL) cell->value.boolean=value!=0;
    else {cell->value.integer.words[0]=(uint32_t)(value<0?-value:value);cell->value.integer.negative=value<0;}
}
static void scalar_store(Y *y,YCell *cell,int64_t value,YLoc loc) {
    scalar_store_valid(y,cell,scalar_checked(y,value,cell->value.type,loc),loc);
}
static bool scalar_statements(Y *y,YNode *node) {
    if(!node) return true;
    if(node->fast_statement) return node->fast_statement==2;
    bool eligible=false;
    switch(node->kind) {
    case YN_EMPTY: case YN_BREAK: case YN_CONTINUE: eligible=true;break;
    case YN_BLOCK:
        eligible=true;
        for(size_t i=0;eligible && i<node->body.size;++i) eligible=scalar_statements(y,node->body.data[i]);
        break;
    case YN_VARIABLE:
        if(!node->binding || !node->type) break;
        eligible=scalar_type(node->type)?(!node->a || scalar_tree(y,node->a)):
            node->type->kind==Y_ARRAY && scalar_type(node->type->element) && !node->a;
        if(!scalar_name(node) && ((YBinding *)node->binding)->scope->owner) eligible=false;
        break;
    case YN_ASSIGN:
        if(node->left.size==1 && node->right.size==1) {
            YNode *target=node->left.data[0];
            eligible=(scalar_name(target) || (target->kind==YN_INDEX && scalar_tree(y,target))) &&
                     scalar_type(target->type) && scalar_tree(y,node->right.data[0]);
            if(eligible && strcmp(node->op,"=")) {
                char op[4]={0};size_t length=strlen(node->op);memcpy(op,node->op,length-1);
                node->fast_opcode=scalar_opcode(op);eligible=node->fast_opcode!=FS_NONE;
            }
        }
        break;
    case YN_IF:
        eligible=scalar_tree(y,node->a) && scalar_statements(y,node->first) && scalar_statements(y,node->second);break;
    case YN_WHILE:
        eligible=scalar_tree(y,node->a) && scalar_statements(y,node->first);break;
    case YN_FOR:
        eligible=(!node->a || scalar_tree(y,node->a)) && scalar_statements(y,node->first) &&
                 scalar_statements(y,node->second) && scalar_statements(y,node->third);break;
    case YN_RETURN:
        eligible=true;
        for(size_t i=0;eligible && i<node->right.size;++i) eligible=scalar_tree(y,node->right.data[i]);
        break;
    default:break;
    }
    node->fast_statement=eligible?2:1;return eligible;
}
static void scalar_tick(Y *y,YNode *node) {
    if(!y->collecting && y->objects.size && y->steps>=y->next_collection) {
        bool running=y->scalar_running;y->scalar_running=false;
        y->next_collection=y->steps+128;y_collect(y,false);
        y->scalar_running=running;++y->scalar_epoch;
    }
    if(++y->steps>y->step_limit) y_fail(y,node->token.loc,"execution step limit exceeded");
}
static int scalar_execute(Y *y,YNode *node,YFlow *result,bool track) {
    if(!node) return 0;
    if(track) scalar_tick(y,node);YLoc loc=node->token.loc;
    switch(node->kind) {
    case YN_EMPTY:return 0;
    case YN_BREAK:return 2;
    case YN_CONTINUE:return 3;
    case YN_BLOCK:
        for(size_t i=0;i<node->body.size;++i) {
            int flow=scalar_execute(y,node->body.data[i],result,track);if(flow) return flow;
        }
        return 0;
    case YN_VARIABLE: {
        YBinding *bound=scalar_binding(y,node);YValue value={0};value.type=node->type;
        if(scalar_type(node->type)) {
            int64_t number=node->a?scalar_checked(y,scalar_eval(y,node->a),node->type,loc):0;
            if(bound->cell && bound->cell->alive && !bound->cell->alias) {
                bound->cell->scalar=number;
                if(node->type->kind==Y_BOOL) bound->cell->value.boolean=number!=0;
                else {bound->cell->value.integer.words[0]=(uint32_t)(number<0?-number:number);bound->cell->value.integer.negative=number<0;}
                return 0;
            }
            if(node->type->kind==Y_BOOL) value.boolean=number!=0;
            else {value.integer.words[0]=(uint32_t)(number<0?-number:number);value.integer.negative=number<0;}
        } else value=y_default(y,node->type);
        bound->cell=y_cell(y,value,node->readonly);
        bound->scalar_array=value.aggregate;bound->scalar_epoch=y->scalar_epoch;
        if(y->active) y_push(y,&y->current->owned,bound->cell);
        return 0;
    }
    case YN_ASSIGN: {
        YNode *target=node->left.data[0];
        YCell *cell=target->kind==YN_NAME?scalar_binding(y,target)->cell:scalar_element(y,target);
        int64_t old=node->fast_opcode?scalar_read(y,cell,loc):0;
        int64_t value=scalar_eval(y,node->right.data[0]);
        if(node->fast_opcode) value=scalar_operation(y,node->fast_opcode,old,value,target->type,loc);
        else if(target->type!=((YNode *)node->right.data[0])->type) value=scalar_checked(y,value,target->type,loc);
        scalar_store_valid(y,cell,value,loc);return 0;
    }
    case YN_IF:return scalar_execute(y,scalar_eval(y,node->a)?node->first:node->second,result,track);
    case YN_WHILE: case YN_FOR: {
        if(node->kind==YN_FOR) {int initial=scalar_execute(y,node->first,result,track);if(initial) return initial;}
        while(!node->a || scalar_eval(y,node->a)) {
            if(track && ++y->steps>y->step_limit) y_fail(y,loc,"execution step limit exceeded");
            int flow=scalar_execute(y,node->kind==YN_WHILE?node->first:node->second,result,track);
            if(flow==1) return flow;
            if(flow==2) break;
            if(node->kind==YN_FOR) {int step=scalar_execute(y,node->third,result,track);if(step) return step;}
        }
        return 0;
    }
    case YN_RETURN:
        for(size_t i=0;i<node->right.size;++i) {
            YNode *expression=node->right.data[i];int64_t number=scalar_eval(y,expression);
            YValue *value=y_alloc(y,sizeof(*value));value->type=expression->type;
            if(expression->type->kind==Y_BOOL) value->boolean=number!=0;
            else {value->integer.words[0]=(uint32_t)(number<0?-number:number);value->integer.negative=number<0;}
            y_push(y,&result->values,value);
        }
        return 1;
    default:y_fail(y,loc,"invalid scalar statement");
    }
}
