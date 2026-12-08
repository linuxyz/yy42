/* Straight-line numeric leaves lower once to checked register instructions.
   Branches, arrays, calls and collection/budget boundaries keep the AST path. */
enum { NP_CAST = 32, NP_NEG, NP_NOT, NP_BITNOT, NP_GLOBAL, NP_RETURN,
       NP_LIMIT = 256 };
typedef struct {
    unsigned char op;
    uint16_t out, a, b;
    YType *from, *type;
    YNode *site;
} NumberInstruction;
typedef struct {
    NumberInstruction code[NP_LIMIT];
    double constants[NP_LIMIT];
    uint16_t constant_slots[NP_LIMIT];
    uint16_t parameter_slots[NUMBER_SLOTS];
    size_t count, registers, constant_count;
    YFunction *function;
    bool failed;
} NumberPlan;
static uint16_t number_register(NumberPlan *p) {
    if (p->registers >= NP_LIMIT) { p->failed = true; return 0; }
    return (uint16_t)p->registers++;
}
static void number_emit(NumberPlan *p, unsigned char op, uint16_t out,
                        uint16_t a, uint16_t b, YType *from, YType *type, YNode *site) {
    if (p->count >= NP_LIMIT) { p->failed = true; return; }
    p->code[p->count++] = (NumberInstruction){op,out,a,b,from,type,site};
}
static uint16_t number_expression(NumberPlan *p, YNode *n) {
    if (p->failed) return 0;
    if (n->kind == YN_NAME && ((YBinding *)n->binding)->scope == p->function->scope)
        return (uint16_t)((YBinding *)n->binding)->slot_index;
    uint16_t out = number_register(p), a = 0, b = 0;
    switch (n->kind) {
    case YN_LITERAL:
        if (p->constant_count >= NP_LIMIT) { p->failed = true; return 0; }
        p->constant_slots[p->constant_count] = out;
        p->constants[p->constant_count++] = n->type->kind == Y_FLOAT ? n->literal_value->real :
            n->type->kind == Y_BOOL ? !strcmp(n->token.text.data,"true") : (double)narrow_value(n->literal_value);
        return out;
    case YN_NAME: number_emit(p,NP_GLOBAL,out,0,0,NULL,n->type,n); return out;
    case YN_CALL:
        if (!n->op || strcmp(n->op,"cast")) break;
        a = number_expression(p,n->body.data[0]);
        number_emit(p,NP_CAST,out,a,0,((YNode *)n->body.data[0])->type,n->type,n); return out;
    case YN_UNARY:
        a = number_expression(p,n->a);
        number_emit(p,n->op[0]=='-'?NP_NEG:n->op[0]=='!'?NP_NOT:n->op[0]=='~'?NP_BITNOT:NP_CAST,
                    out,a,0,n->a->type,n->type,n); return out;
    case YN_BINARY:
        if (n->fast_opcode == FS_LAND || n->fast_opcode == FS_LOR) break;
        a = number_expression(p,n->a); b = number_expression(p,n->b);
        number_emit(p,n->fast_opcode,out,a,b,NULL,n->type,n); return out;
    default: break;
    }
    p->failed = true; return 0;
}
static void number_statement(NumberPlan *p, YNode *n) {
    if (!n || p->failed) return;
    if (n->kind == YN_EMPTY) return;
    if (n->kind == YN_BLOCK) {
        for (size_t i=0;i<n->body.size;++i) number_statement(p,n->body.data[i]);
        return;
    }
    if (n->kind == YN_VARIABLE && ((YBinding *)n->binding)->scope == p->function->scope) {
        uint16_t value;
        if (n->a) value = number_expression(p,n->a);
        else {
            value = number_register(p);
            if (p->constant_count >= NP_LIMIT) { p->failed=true; return; }
            p->constant_slots[p->constant_count]=value;p->constants[p->constant_count++]=0;
        }
        number_emit(p,NP_CAST,(uint16_t)((YBinding *)n->binding)->slot_index,value,0,
                    n->a?n->a->type:n->type,n->type,n); return;
    }
    if (n->kind == YN_RETURN) {
        YNode *value=n->right.data[0];uint16_t reg=number_expression(p,value);
        number_emit(p,NP_RETURN,0,reg,0,value->type,p->function->results.data[0],n); return;
    }
    p->failed=true;
}
static void *number_compile(Y *y, YFunction *f) {
    NumberPlan plan={0};plan.function=f;plan.registers=f->scope->bindings.size;
    number_statement(&plan,f->body);
    if (plan.failed || !plan.count || plan.code[plan.count-1].op != NP_RETURN) return NULL;
    for (size_t i=0;i<f->params.size;++i) {
        YParam *parameter=f->params.data[i];
        plan.parameter_slots[i]=!strcmp(parameter->name,"_")?UINT16_MAX:
            (uint16_t)y_find(f->scope,parameter->name)->slot_index;
    }
    NumberPlan *out=y_alloc(y,sizeof(*out));*out=plan;return out;
}
static double number_call_plan(Y *y, YNode *call, NumberFrame *caller) {
    YFunction *function=call->function;NumberPlan *p=function->numeric_plan;
    double registers[NP_LIMIT];
    for (size_t i=0;i<function->params.size;++i) {
        YParam *parameter=function->params.data[i];YNode *arg=call->body.data[i];
        double value=number_eval(y,arg,caller);
        if(arg->type!=parameter->type)value=number_convert(y,value,arg->type,parameter->type,call->token.loc);
        if(p->parameter_slots[i]!=UINT16_MAX)registers[p->parameter_slots[i]]=value;
    }
    if(y->depth++>=256)y_fail(y,call->token.loc,"call stack exhausted");
    for (size_t i=0;i<p->constant_count;++i) registers[p->constant_slots[i]]=p->constants[i];
    for (size_t pc=0;pc<p->count;++pc) {
        NumberInstruction *op=&p->code[pc];double x=0;
        if (op->op != NP_GLOBAL) x=registers[op->a];
        switch (op->op) {
        case NP_GLOBAL: registers[op->out]=number_get(y,((YBinding *)op->site->binding)->cell,op->site->token.loc);break;
        case NP_CAST:
            registers[op->out]=op->from==op->type?x:number_convert(y,x,op->from,op->type,op->site->token.loc);break;
        case NP_NEG: registers[op->out]=number_convert(y,-x,op->type,op->type,op->site->token.loc);break;
        case NP_NOT: registers[op->out]=!x;break;
        case NP_BITNOT:
            registers[op->out]=(double)(op->type->sign?-1-(int64_t)x:((INT64_C(1)<<op->type->bits)-1)^(int64_t)x);break;
        case NP_RETURN: {
            double result=op->from==op->type?x:number_convert(y,x,op->from,op->type,op->site->token.loc);
            --y->depth;return result;
        }
        default: registers[op->out]=number_op(y,op->op,x,registers[op->b],op->type,op->site->token.loc);break;
        }
    }
    y_fail(y,p->function->loc,"numeric function fell through");
}
