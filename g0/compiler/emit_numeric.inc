/* Typed numeric C lowering. Managed storage is consulted at region boundaries;
   expressions, loop variables and element accesses use concrete C types. */
typedef struct {size_t id;YType*type;} RawValue;
typedef struct RawLoop {struct RawLoop*parent;size_t next,end;} RawLoop;
typedef struct {Graph*g;YFunction*leaf;YVec symbols,private_symbols;size_t serial;RawLoop*loop;} RawC;
static const char *raw_type(YType*t){
    if(!t)return NULL;
    if(t->kind==Y_BOOL)return "bool";
    if(t->kind==Y_FLOAT)return t->bits==32?"float":"double";
    if(t->kind!=Y_INT || t->bits>32)return NULL;
    if(t->sign)return t->bits==8?"int8_t":t->bits==16?"int16_t":"int32_t";
    return t->bits==8?"uint8_t":t->bits==16?"uint16_t":"uint32_t";
}
static bool raw_pure(YFunction*f,YNode*n){
    if(!n)return true;
    if(n->kind==YN_NAME&&(!n->binding||((YBinding*)n->binding)->scope!=f->scope))return false;
    if(n->kind==YN_CALL){if(!n->op||strcmp(n->op,"cast"))return false;}
    else if(!raw_pure(f,n->a))return false;
    if(!raw_pure(f,n->b)||!raw_pure(f,n->c)||!raw_pure(f,n->first)||!raw_pure(f,n->second)||!raw_pure(f,n->third))return false;
    YVec v[]={n->body,n->left,n->right};for(size_t k=0;k<3;++k)for(size_t i=0;i<v[k].size;++i)if(!raw_pure(f,v[k].data[i]))return false;
    return true;
}
static bool raw_statement(YNode*,unsigned,bool);
static bool raw_array_parameter(const YParam *parameter) {
    YType *type = parameter->type;
    return parameter->readonly && type->kind == Y_ARRAY &&
           type->shape[0] >= -1 && raw_type(type->element);
}
static bool raw_leaf(YFunction *f) {
    if (!f || f->builtin || f->external || f->owner || f->returns_position ||
        !f->scope || !f->body || f->results.size != 1 || !raw_type(f->results.data[0]))
        return false;
    for (size_t i = 0; i < f->params.size; ++i) {
        YParam *parameter = f->params.data[i];
        if (!raw_type(parameter->type) && !raw_array_parameter(parameter)) return false;
    }
    return raw_pure(f, f->body) && raw_statement(f->body, 0, true);
}
static const char *raw_export(Graph *g, YFunction *function) {
    size_t id = lookup(g, function);
    if (id == SIZE_MAX || g->objects[id].unit == SIZE_MAX) return NULL;
    YCModule *module = g->output->modules.data[g->objects[id].unit];
    if (!function->name || function->name[0] == '_') return NULL;
    for (size_t i = 0; i < module->exports.size; ++i) {
        YCExport *entry = module->exports.data[i];
        if (!entry->kind && entry->definition == function) return entry->symbol;
    }
    return NULL;
}
static void raw_leaf_name(Graph *g, YFunction *function, size_t id) {
    const char *symbol = raw_export(g, function);
    if (symbol) print(g, "%s__typed", symbol);
    else print(g, "nr_leaf_%zu", id);
}
static bool raw_binding(YNode *n) {
    if (!n || n->kind != YN_NAME || !n->binding) return false;
    YBinding *binding = n->binding;
    /* Foreach aliases live in the traversal frame and may share array storage. */
    return !binding->each_local && !binding->scope->owner && n->name[0] != '$';
}
static bool raw_expression(YNode*n){
    if(!n)return true;
    if(!raw_type(n->type)||n->rhs_field)return false;
    switch(n->kind){
    case YN_LITERAL:return n->literal_value!=NULL;
    case YN_NAME:return raw_binding(n);
    case YN_INDEX:
        if(!raw_binding(n->a) || n->a->type->kind!=Y_ARRAY || n->op || n->body.size!=n->a->type->rank)return false;
        for(size_t i=0;i<n->body.size;++i)if(!raw_expression(n->body.data[i])||((YNode*)n->body.data[i])->type->kind!=Y_INT)return false;
        return true;
    case YN_MEMBER:return raw_binding(n->a) && n->a->type->kind==Y_ARRAY && !strcmp(n->name,"len");
    case YN_UNARY:return !n->function && raw_expression(n->a);
    case YN_BINARY:return !n->function && raw_expression(n->a)&&raw_expression(n->b);
    case YN_CONDITIONAL:return raw_expression(n->a)&&raw_expression(n->b)&&raw_expression(n->c);
    case YN_CALL:
        if(n->op){if(strcmp(n->op,"cast"))return false;}
        else if (!n->a ||
                 !(n->a->kind == YN_NAME ||
                   (n->a->kind == YN_MEMBER && n->a->a && n->a->a->type &&
                    n->a->a->type->kind == Y_MODULE && raw_leaf(n->function))) ||
                 !(n->number_unary || n->number_binary || raw_leaf(n->function))) return false;
        if(n->function && n->body.size!=n->function->params.size)return false;
        for (size_t i = 0; i < n->body.size; ++i) {
            YNode *argument = n->body.data[i];
            if (n->argument_fields && n->argument_fields[i]) return false;
            if (n->function && raw_array_parameter(n->function->params.data[i])) {
                if (!raw_binding(argument) || argument->copy_arg ||
                    !argument->type || argument->type->kind != Y_ARRAY) return false;
            } else if (!raw_expression(argument)) return false;
        }
        return true;
    default:return false;
    }
}
static bool raw_statement(YNode*n,unsigned loops,bool leaf){
    if(!n)return true;
    switch(n->kind){
    case YN_EMPTY:return true;
    case YN_BLOCK:for(size_t i=0;i<n->body.size;++i)if(!raw_statement(n->body.data[i],loops,leaf))return false;return true;
    case YN_VARIABLE:return raw_type(n->type)&&n->binding&&!((YBinding*)n->binding)->scope->owner&&raw_expression(n->a);
    case YN_ASSIGN:return n->left.size==1&&n->right.size==1&&raw_expression(n->left.data[0])&&raw_expression(n->right.data[0])&&
        (((YNode*)n->left.data[0])->kind==YN_NAME||((YNode*)n->left.data[0])->kind==YN_INDEX);
    case YN_IF:return raw_expression(n->a)&&raw_statement(n->first,loops,leaf)&&raw_statement(n->second,loops,leaf);
    case YN_FOR:return raw_expression(n->a)&&raw_statement(n->first,loops,leaf)&&raw_statement(n->second,loops+1,leaf)&&raw_statement(n->third,loops,leaf);
    case YN_WHILE:return raw_expression(n->a)&&raw_statement(n->first,loops+1,leaf);
    case YN_BREAK:case YN_CONTINUE:return loops!=0;
    case YN_RETURN:return leaf&&n->right.size==1&&raw_expression(n->right.data[0]);
    default:return false;
    }
}
static bool raw_region(YNode*n){
    return !native_plan(n) &&
        (n->kind==YN_BLOCK||n->kind==YN_FOR||n->kind==YN_WHILE)&&raw_statement(n,0,false);
}
static void raw_collect(RawC*c,YNode*n){
    if(!n)return;
    if((n->kind==YN_NAME||n->kind==YN_VARIABLE)&&n->binding){
        YBinding*b=n->binding;bool seen=false;
        if(raw_type(b->type)||(b->type->kind==Y_ARRAY&&raw_type(b->type->element))){
            for(size_t i=0;i<c->symbols.size;++i)if(c->symbols.data[i]==b)seen=true;
            if(!seen)y_push(c->g->y,&c->symbols,b);
        }
    }
    raw_collect(c,n->a);raw_collect(c,n->b);raw_collect(c,n->c);raw_collect(c,n->first);raw_collect(c,n->second);raw_collect(c,n->third);
    YVec vectors[]={n->body,n->left,n->right};
    for(size_t v=0;v<3;++v)for(size_t i=0;i<vectors[v].size;++i)raw_collect(c,vectors[v].data[i]);
}
static size_t raw_symbol(RawC*c,YBinding*b){for(size_t i=0;i<c->symbols.size;++i)if(c->symbols.data[i]==b)return i;y_fail(c->g->y,(YLoc){0},"missing numeric symbol");return 0;}
static void raw_loc(RawC*c,YNode*n){source_line(c->g,n->token.loc);print(c->g,"loc=(YLoc){");text(c->g,n->token.loc.file);print(c->g,",%d,%d};\n",n->token.loc.line,n->token.loc.column);}
static bool raw_local(RawC*c,YBinding*b){
    if(c->leaf&&b->scope==c->leaf->scope)return true;
    for(size_t i=0;i<c->private_symbols.size;++i)if(c->private_symbols.data[i]==b)return true;
    return false;
}
static bool raw_contains(YNode*root,YNode*node,YBinding*declaration){
    if(!root)return false;
    if(node&&root==node)return true;
    if(declaration&&root->kind==YN_VARIABLE&&root->binding==declaration)return true;
    if(raw_contains(root->a,node,declaration)||raw_contains(root->b,node,declaration)||raw_contains(root->c,node,declaration)||
       raw_contains(root->first,node,declaration)||raw_contains(root->second,node,declaration)||raw_contains(root->third,node,declaration))return true;
    YVec v[]={root->body,root->left,root->right};for(size_t k=0;k<3;++k)for(size_t i=0;i<v[k].size;++i)if(raw_contains(v[k].data[i],node,declaration))return true;
    return false;
}
static void raw_private_locals(RawC*c,YNode*root){
    Graph*g=c->g;
    for(size_t s=0;s<c->symbols.size;++s){YBinding*b=c->symbols.data[s];bool local=false,escapes=false;
        if(!raw_type(b->type)||!raw_contains(root,NULL,b))continue;
        for(size_t i=0;i<g->size;++i)if(g->objects[i].kind==CF&&((YFunction*)g->objects[i].pointer)->scope==b->scope)local=true;
        if(!local)continue;
        for(size_t i=0;i<g->size;++i)if(g->objects[i].kind==CN){YNode*n=g->objects[i].pointer;
            if(n->kind==YN_NAME&&n->binding==b&&!raw_contains(root,n,NULL)){escapes=true;break;}
        }
        if(!escapes)y_push(g->y,&c->private_symbols,b);
    }
}
static void raw_read(RawC*c,YNode*n){
    Graph*g=c->g;YBinding*b=n->binding;size_t s=raw_symbol(c,b);raw_loc(c,n);
    if(raw_local(c,b)){print(g,"if(!q%zu)y_fail(y,loc,\"variable not bound\");\n",s);return;}
    print(g,"if(!q%zu){c%zu=y_c_raw_slot(y,b%zu,false,loc);memcpy(&s%zu,y_cell_bytes(c%zu),sizeof(s%zu));q%zu=true;}\n",s,s,s,s,s,s,s);
}
static void raw_array(RawC*c,YNode*name,bool write){
    Graph*g=c->g;size_t s=raw_symbol(c,name->binding);raw_loc(c,name);
    if (raw_local(c, name->binding)) return; /* readonly array parameters already carry storage */
    print(g,"if(!a%zu){a%zu=y_c_raw_array(y,b%zu,%s,loc);d%zu=y_array_data(a%zu);}\n",s,s,s,write?"true":"false",s,s);
    if(write)print(g,"if(!w%zu){y_c_raw_slot(y,b%zu,true,loc);w%zu=true;}\n",s,s,s);
}
static RawValue raw_eval(RawC*,YNode*);
static RawValue raw_convert(RawC*c,RawValue v,YType*t,YNode*n){
    if(v.type==t)return v;
    Graph*g=c->g;size_t out=c->serial++;raw_loc(c,n);
    if(t->kind==Y_INT && (g->options->checks&Y_CHECK_OVERFLOW)){
        double low=t->sign?-(double)(INT64_C(1)<<(t->bits-1)):0;
        double high=(double)((UINT64_C(1)<<(t->bits-(t->sign?1:0)))-1);
        print(g,"double z%zu=%s((double)t%zu);if(!isfinite(z%zu)||z%zu<%.17g||z%zu>%.17g)y_fail(y,loc,\"integer overflow or conversion outside target range\");\n",out,v.type->kind==Y_FLOAT?"trunc":"",v.id,out,out,low,out,high);
    }
    print(g,"%s t%zu=(%s)t%zu;\n",raw_type(t),out,raw_type(t),v.id);
    if(t->kind==Y_FLOAT){
        if(g->options->checks&Y_CHECK_FINITE)print(g,"if(!isfinite(t%zu))y_fail(y,loc,\"non-finite float conversion\");\n",out);
        if(v.type->kind==Y_INT&&(g->options->checks&Y_CHECK_OVERFLOW))print(g,"if((double)t%zu!=(double)t%zu)y_fail(y,loc,\"inexact integer to float conversion\");\n",out,v.id);
        print(g,"if(t%zu==0)t%zu=0;\n",out,out);
    }
    return (RawValue){out,t};
}
static RawValue raw_binary(RawC*c,const char*op,RawValue a,RawValue b,YType*t,YNode*n){
    Graph*g=c->g;size_t out=c->serial++;raw_loc(c,n);
    bool comparison=t->kind==Y_BOOL;
    if(comparison){print(g,"bool t%zu=((%s)t%zu)%s((%s)t%zu);\n",out,a.type->kind==Y_FLOAT||b.type->kind==Y_FLOAT?"double":"int64_t",a.id,op,a.type->kind==Y_FLOAT||b.type->kind==Y_FLOAT?"double":"int64_t",b.id);return (RawValue){out,t};}
    if(t->kind==Y_FLOAT){
        a=raw_convert(c,a,t,n);b=raw_convert(c,b,t,n);raw_loc(c,n);
        if(!strcmp(op,"/")&&(g->options->checks&Y_CHECK_DIVISION))print(g,"if(t%zu==0)y_fail(y,loc,\"division by zero\");\n",b.id);
        print(g,"%s t%zu=t%zu%s t%zu;\n",raw_type(t),out,a.id,op,b.id);
        if(g->options->checks&Y_CHECK_FINITE)print(g,"if(!isfinite(t%zu))y_fail(y,loc,\"non-finite arithmetic result\");\n",out);
        print(g,"if(t%zu==0)t%zu=0;\n",out,out);return (RawValue){out,t};
    }
    bool shift=!strcmp(op,"<<")||!strcmp(op,">>");
    if(!strcmp(op,"*")&&!t->sign&&t->bits==32){
        print(g,"uint64_t product%zu=(uint64_t)t%zu*(uint64_t)t%zu;\n",out,a.id,b.id);
        if(g->options->checks&Y_CHECK_OVERFLOW)print(g,"if(product%zu>UINT64_C(4294967295))y_fail(y,loc,\"integer overflow or conversion outside target range\");\n",out);
        print(g,"uint32_t t%zu=(uint32_t)product%zu;\n",out,out);return (RawValue){out,t};
    }
    if((!strcmp(op,"/")||!strcmp(op,"%"))&&(g->options->checks&Y_CHECK_DIVISION))print(g,"if(t%zu==0)y_fail(y,loc,\"division by zero\");\n",b.id);
    if(shift&&(g->options->checks&Y_CHECK_SHIFT)){
        print(g,"if((int64_t)t%zu<0||(int64_t)t%zu>=%d)y_fail(y,loc,\"invalid shift count\");\n",b.id,b.id,t->bits);
        if(!strcmp(op,"<<"))print(g,"if((int64_t)t%zu<0)y_fail(y,loc,\"left shift requires nonnegative value\");\n",a.id);
    }
    if(!strcmp(op,"<<"))print(g,"int64_t z%zu=(int64_t)t%zu*(INT64_C(1)<<(unsigned)t%zu);\n",out,a.id,b.id);
    else if(!strcmp(op,">>"))print(g,"int64_t k%zu=INT64_C(1)<<(unsigned)t%zu;int64_t z%zu=(int64_t)t%zu>=0?(int64_t)t%zu/k%zu:-((-(int64_t)t%zu+k%zu-1)/k%zu);\n",out,b.id,out,a.id,a.id,out,a.id,out,out);
    else print(g,"int64_t z%zu=(int64_t)t%zu%s(int64_t)t%zu;\n",out,a.id,op,b.id);
    char tmp[48];snprintf(tmp,sizeof(tmp),"z%zu",out);checked_value(g,tmp,t);
    print(g,"%s t%zu=(%s)z%zu;\n",raw_type(t),out,raw_type(t),out);return (RawValue){out,t};
}
static size_t raw_address(RawC*c,YNode*n,bool write){
    Graph*g=c->g;size_t s=raw_symbol(c,n->a->binding),out=c->serial++;raw_array(c,n->a,write);
    print(g,"size_t off%zu=0;\n",out);
    for(size_t i=0;i<n->body.size;++i){
        RawValue index=raw_eval(c,n->body.data[i]);size_t ix=c->serial++;raw_loc(c,n);
        print(g,"int64_t ix%zu=(int64_t)t%zu;if(ix%zu<0)ix%zu+=a%zu->shape[%zu];\n",ix,index.id,ix,ix,s,i);
        if(g->options->checks&Y_CHECK_BOUNDS)print(g,"if(ix%zu<0||ix%zu>=a%zu->shape[%zu])y_fail(y,loc,\"array index out of bounds\");\n",ix,ix,s,i);
        print(g,"off%zu+=(size_t)ix%zu*(a%zu->rank==1?1:a%zu->strides[%zu]);\n",out,ix,s,s,i);
    }
    print(g,"unsigned char*p%zu=d%zu+off%zu*sizeof(%s);\n",out,s,out,raw_type(n->type));return out;
}
static RawValue raw_eval(RawC*c,YNode*n){
    Graph*g=c->g;RawValue a,b;size_t out=c->serial++;
    switch(n->kind){
    case YN_LITERAL:
        print(g,"%s t%zu=",raw_type(n->type),out);
        if(n->type->kind==Y_FLOAT)print(g,"(%s)%.17g",raw_type(n->type),n->literal_value->real);
        else if(n->type->kind==Y_BOOL)print(g,"%s",n->literal_value->boolean?"true":"false");
        else {YInt*v=&n->literal_value->integer;print(g,"(%s)%sINT64_C(%" PRIu64 ")",raw_type(n->type),v->negative?"-":"",(uint64_t)v->words[0]);}
        print(g,";\n");break;
    case YN_NAME:{size_t s=raw_symbol(c,n->binding);raw_read(c,n);print(g,"%s t%zu=s%zu;\n",raw_type(n->type),out,s);break;}
    case YN_INDEX:{size_t address=raw_address(c,n,false);print(g,"%s t%zu;memcpy(&t%zu,p%zu,sizeof(t%zu));\n",raw_type(n->type),out,out,address,out);break;}
    case YN_MEMBER:{size_t s=raw_symbol(c,n->a->binding);raw_array(c,n->a,false);print(g,"int32_t t%zu=(int32_t)a%zu->size;\n",out,s);break;}
    case YN_UNARY:
        a=raw_eval(c,n->a);
        if(!strcmp(n->op,"!"))print(g,"bool t%zu=!t%zu;\n",out,a.id);
        else if(!strcmp(n->op,"+"))return a;
        else if(!strcmp(n->op,"-")){
            if(n->type->kind==Y_FLOAT){print(g,"%s t%zu=-t%zu;if(t%zu==0)t%zu=0;\n",raw_type(n->type),out,a.id,out,out);}
            else{print(g,"int64_t z%zu=-(int64_t)t%zu;\n",out,a.id);char tmp[48];snprintf(tmp,sizeof(tmp),"z%zu",out);checked_value(g,tmp,n->type);print(g,"%s t%zu=(%s)z%zu;\n",raw_type(n->type),out,raw_type(n->type),out);}
        }else print(g,"%s t%zu=(%s)~t%zu;\n",raw_type(n->type),out,raw_type(n->type),a.id);
        break;
    case YN_BINARY:
        a=raw_eval(c,n->a);
        if(!strcmp(n->op,"&&")||!strcmp(n->op,"||")){
            print(g,"bool t%zu=t%zu;if(%st%zu){\n",out,a.id,!strcmp(n->op,"||")?"!":"",out);b=raw_eval(c,n->b);print(g,"t%zu=t%zu;}\n",out,b.id);break;
        }
        b=raw_eval(c,n->b);return raw_binary(c,n->op,a,b,n->type,n);
    case YN_CONDITIONAL:
        a=raw_eval(c,n->a);print(g,"%s t%zu;if(t%zu){\n",raw_type(n->type),out,a.id);
        b=raw_convert(c,raw_eval(c,n->b),n->type,n);print(g,"t%zu=t%zu;}else{\n",out,b.id);
        b=raw_convert(c,raw_eval(c,n->c),n->type,n);print(g,"t%zu=t%zu;}\n",out,b.id);break;
    case YN_CALL:{
        if(n->op)return raw_convert(c,raw_eval(c,n->body.data[0]),n->type,n);
        RawValue*args=y_alloc(g->y,n->body.size*sizeof(*args));
        for (size_t i = 0; i < n->body.size; ++i) {
            YParam *parameter = n->function->params.data[i];
            YNode *argument = n->body.data[i];
            if (raw_array_parameter(parameter)) {
                raw_array(c, argument, false);
                args[i] = (RawValue){raw_symbol(c, argument->binding), parameter->type};
            } else args[i] = raw_convert(c,raw_eval(c,argument),parameter->type,n);
        }
        raw_loc(c,n);
        if(raw_leaf(n->function)){
            print(g,"%s t%zu=",raw_type(n->type),out);
            raw_leaf_name(g,n->function,lookup(g,n->function));
            print(g,"(y,loc");
            for(size_t i=0;i<n->body.size;++i)print(g,args[i].type->kind==Y_ARRAY?",a%zu":",t%zu",args[i].id);print(g,");\n");
        }else{
            print(g,"double math%zu;if(y->depth++>=256)y_fail(y,loc,\"call stack exhausted\");y_runtime_check(y,%s(y_runtime(y)",out,n->function->builtin->runtime_symbol);
            for(size_t i=0;i<n->body.size;++i)print(g,",(double)t%zu",args[i].id);print(g,",&math%zu),loc);--y->depth;\n",out);
            print(g,"%s t%zu=(%s)math%zu;\n",raw_type(n->type),out,raw_type(n->type),out);
        }break;
    }
    default:y_fail(g->y,n->token.loc,"unsupported raw numeric expression");
    }
    return (RawValue){out,n->type};
}
static void raw_commit(RawC*c,size_t s,RawValue value){
    Graph*g=c->g;YBinding*b=c->symbols.data[s];print(g,"s%zu=t%zu;q%zu=true;\n",s,value.id,s);
    if(!raw_local(c,b)){
        print(g,"memcpy(y_cell_bytes(c%zu),&s%zu,sizeof(s%zu));\n",s,s,s);
        if(b->type->kind!=Y_FLOAT)print(g,"c%zu->scalar=(int64_t)s%zu;\n",s,s);
    }
}
static void raw_emit_statement(RawC*c,YNode*n){
    if(!n)return;Graph*g=c->g;RawValue value;size_t s;
    switch(n->kind){
    case YN_EMPTY:return;
    case YN_BLOCK:for(size_t i=0;i<n->body.size;++i)raw_emit_statement(c,n->body.data[i]);return;
    case YN_VARIABLE:
        s=raw_symbol(c,n->binding);
        if(n->a)value=raw_convert(c,raw_eval(c,n->a),n->type,n);
        else {value=(RawValue){c->serial++,n->type};print(g,"%s t%zu=0;\n",raw_type(n->type),value.id);}
        if(!raw_local(c,n->binding)){
            print(g,"if(!c%zu)c%zu=y_c_raw_init(y,b%zu,",s,s,s);reference(g,n->type,CT);print(g,",%s);\n",n->readonly?"true":"false");
        }
        raw_commit(c,s,value);return;
    case YN_ASSIGN:{
        YNode*at=n->left.data[0];bool named=at->kind==YN_NAME,compound=strcmp(n->op,"=")!=0;size_t address=0;RawValue old={0};
        if(named){s=raw_symbol(c,at->binding);raw_read(c,at);if(!raw_local(c,at->binding)){raw_loc(c,at);print(g,"y_c_raw_slot(y,b%zu,true,loc);\n",s);}if(compound){old=(RawValue){c->serial++,at->type};print(g,"%s t%zu=s%zu;\n",raw_type(at->type),old.id,s);}}
        else{address=raw_address(c,at,true);if(compound){old=(RawValue){c->serial++,at->type};print(g,"%s t%zu;memcpy(&t%zu,p%zu,sizeof(t%zu));\n",raw_type(at->type),old.id,old.id,address,old.id);}}
        value=raw_eval(c,n->right.data[0]);
        if(compound){char op[4]={0};memcpy(op,n->op,strlen(n->op)-1);value=raw_binary(c,op,old,value,n->syntax?n->syntax:at->type,n);}
        value=raw_convert(c,value,at->type,n);
        if(named)raw_commit(c,s,value);else print(g,"memcpy(p%zu,&t%zu,sizeof(t%zu));\n",address,value.id,value.id);return;
    }
    case YN_IF:
        value=raw_eval(c,n->a);print(g,"if(t%zu){\n",value.id);raw_emit_statement(c,n->first);print(g,"}else{\n");raw_emit_statement(c,n->second);print(g,"}\n");return;
    case YN_WHILE:case YN_FOR:{
        if(n->kind==YN_FOR)raw_emit_statement(c,n->first);
        size_t start=c->serial++,next=c->serial++,end=c->serial++;RawLoop loop={c->loop,next,end};c->loop=&loop;
        print(g,"nr_L%zu:;{\n",start);
        if(n->a){value=raw_eval(c,n->a);print(g,"if(!t%zu)goto nr_L%zu;\n",value.id,end);}
        raw_emit_statement(c,n->kind==YN_FOR?n->second:n->first);print(g,"}\nnr_L%zu:;{\n",next);
        if(n->kind==YN_FOR)raw_emit_statement(c,n->third);
        print(g,"}goto nr_L%zu;\nnr_L%zu:;\n",start,end);c->loop=loop.parent;return;
    }
    case YN_BREAK:print(g,"goto nr_L%zu;\n",c->loop->end);return;
    case YN_CONTINUE:print(g,"goto nr_L%zu;\n",c->loop->next);return;
    case YN_RETURN:value=raw_convert(c,raw_eval(c,n->right.data[0]),c->leaf->results.data[0],n);print(g,"--y->depth;return t%zu;\n",value.id);return;
    default:y_fail(g->y,n->token.loc,"unsupported raw numeric statement");
    }
}
static void raw_declarations(RawC*c){
    Graph*g=c->g;
    for(size_t s=0;s<c->symbols.size;++s){YBinding*b=c->symbols.data[s];
        if(!raw_local(c,b)){print(g,"YBinding*b%zu=y_c_raw_binding(y,",s);reference(g,b,CB);print(g,");\n");}
        if(b->type->kind==Y_ARRAY)print(g,"YAggregate*a%zu=NULL;unsigned char*d%zu=NULL;bool w%zu=false;\n",s,s,s);
        else{print(g,"%s s%zu=0;bool q%zu=false;\n",raw_type(b->type),s,s);if(!raw_local(c,b))print(g,"YCell*c%zu=NULL;\n",s);}
    }
}
static void raw_leaf_signature(Graph*g,YFunction*f,size_t id,bool prototype){
    print(g,"%s ",raw_type(f->results.data[0]));
    raw_leaf_name(g,f,id);
    print(g,"(Y*y,YLoc loc");
    for (size_t i = 0; i < f->params.size; ++i) {
        YParam *parameter = f->params.data[i];
        print(g, ",%s arg%zu", raw_array_parameter(parameter) ? "YAggregate*" : raw_type(parameter->type), i);
    }
    print(g,prototype?");\n":"){\n");
}
static void raw_leaf_prototypes(Graph*g){
    for(size_t i=0;i<g->size;++i)if(g->objects[i].kind==CF&&raw_leaf(g->objects[i].pointer)&&!raw_export(g,g->objects[i].pointer))raw_leaf_signature(g,g->objects[i].pointer,i,true);
}
static void raw_emit_leaves(Graph*g,size_t unit){
    for(size_t i=0;i<g->size;++i)if(g->objects[i].unit==unit&&g->objects[i].kind==CF&&raw_leaf(g->objects[i].pointer)){
        YFunction*f=g->objects[i].pointer;RawC c={0};c.g=g;c.leaf=f;raw_collect(&c,f->body);
        raw_leaf_signature(g,f,i,false);print(g,"if(y->depth++>=256)y_fail(y,loc,\"call stack exhausted\");\n");raw_declarations(&c);
        for (size_t k = 0; k < f->params.size; ++k) {
            YParam *parameter = f->params.data[k];
            if (!strcmp(parameter->name,"_")) continue;
            YBinding *binding = y_find(f->scope, parameter->name);
            size_t symbol = 0;
            while (symbol < c.symbols.size && c.symbols.data[symbol] != binding) ++symbol;
            if (symbol == c.symbols.size) continue;
            if (raw_array_parameter(parameter))
                print(g,"a%zu=arg%zu;d%zu=y_array_data(a%zu);\n",symbol,k,symbol,symbol);
            else print(g,"s%zu=arg%zu;q%zu=true;\n",symbol,k,symbol);
        }
        raw_emit_statement(&c,f->body);print(g,"y_fail(y,loc,\"missing numeric return\");return 0;}\n");
    }
}
static void raw_emit_region(Graph*g,YNode*n,size_t id){
    RawC c={0};c.g=g;raw_collect(&c,n);raw_private_locals(&c,n);print(g,"static void nr_region_%zu(Y*y){YLoc loc={0};\n",id);raw_declarations(&c);raw_emit_statement(&c,n);print(g,"}\n");
}
