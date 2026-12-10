#include "yy42.h"
#include "y1_aot.h"
#include <stdlib.h>
#include <string.h>
#include <stddef.h>

typedef struct { size_t live, peak, allocations; } AllocationCount;
typedef union {
#if defined(_MSC_VER) && !defined(__clang__)
    _Alignas(16) unsigned char alignment[16];
#else
    max_align_t alignment;
#endif
    size_t bytes;
} CountHeader;
static void *count_allocate(void *user, size_t bytes) {
    AllocationCount *count=user;CountHeader *header=malloc(sizeof(*header)+bytes);
    if(!header)return NULL;header->bytes=bytes;
    count->live+=bytes;++count->allocations;
    if(count->live>count->peak)count->peak=count->live;
    return header+1;
}
static void count_release(void *user,void *pointer) {
    if(!pointer)return;AllocationCount *count=user;CountHeader *header=(CountHeader *)pointer-1;
    count->live-=header->bytes;free(header);
}
static bool numeric_call_storage(void) {
    AllocationCount count={0};Y1Allocator allocator={&count,count_allocate,count_release};
    Y*y=calloc(1,sizeof(*y));if(!y)return false;
    y->runtime=y1_context_create(&allocator);
    if(setjmp(y->failure)){fprintf(stderr,"numeric storage: %s\n",y->error);y_destroy(y);free(y);return false;}
    y_init(y);y->current=y->globals=y_env(y,y->prelude,"<numeric-storage>.y0");
    const char*source="fn twice(f64 x) f64 {f64 result=x*2.0;return result+1.0;}"
        "i32 i;f64 total;while(i<20000){total+=twice(0.25);i+=1;}assert(total==30000.0);";
    YNode*tree=y_parse(y,(YText){(char*)source,strlen(source)},"<numeric-storage>.y0");
    y_check(y,tree,y->globals);size_t before=count.live,calls=count.allocations;count.peak=before;
    y_exec(y,tree);
    bool ok=count.peak-before<131072 && count.allocations-calls<256;
    size_t steady_calls=count.allocations,steady_live=count.live;
    y_exec(y,tree);
    ok=ok && count.allocations==steady_calls && count.live==steady_live;
    if(!ok)fprintf(stderr,"numeric storage: peak delta=%zu allocations=%zu\n",count.peak-before,count.allocations-calls);
    y_destroy(y);free(y);return ok && count.live==0;
}
static bool typed_call_storage(const char *type) {
    AllocationCount count={0};Y1Allocator allocator={&count,count_allocate,count_release};
    Y*y=calloc(1,sizeof(*y));if(!y)return false;y->runtime=y1_context_create(&allocator);
    if(setjmp(y->failure)){fprintf(stderr,"%s call storage: %s\n",type,y->error);y_destroy(y);free(y);return false;}
    y_init(y);y->current=y->globals=y_env(y,y->prelude,"<typed-storage>.y0");
    char source[2048];snprintf(source,sizeof(source),
        "fn inc(%s x) %s {return x+%s(1);}"
        "fn outer(%s x=%s(2)) (%s,%s) {%s result=inc(x);return result,inc(result);}"
        "i32 i;%s a;%s b;while(i<5000){a,b=outer();a=abs(a);i+=1;}"
        "assert(a==%s(3)&&b==%s(4));",type,type,type,type,type,type,type,type,type,type,type,type);
    YNode*tree=y_parse(y,(YText){source,strlen(source)},"<typed-storage>.y0");
    y_check(y,tree,y->globals);size_t before=count.live,calls=count.allocations;count.peak=before;
    y_exec(y,tree);bool ok=count.peak-before<131072 && count.allocations-calls<256;
    size_t steady_calls=count.allocations,steady_live=count.live;
    y_exec(y,tree);
    ok=ok && count.allocations==steady_calls && count.live==steady_live;
    if(!ok)fprintf(stderr,"%s call storage: peak delta=%zu allocations=%zu\n",type,count.peak-before,count.allocations-calls);
    y_destroy(y);free(y);return ok && count.live==0;
}
static bool all_value_call_storage(void) {
#define CHECK_VALUE_TYPE(type) if(!typed_call_storage(#type))return false;
    CHECK_VALUE_TYPE(i8) CHECK_VALUE_TYPE(i16) CHECK_VALUE_TYPE(i32)
    CHECK_VALUE_TYPE(i64) CHECK_VALUE_TYPE(i128) CHECK_VALUE_TYPE(i256)
    CHECK_VALUE_TYPE(u8) CHECK_VALUE_TYPE(u16) CHECK_VALUE_TYPE(u32)
    CHECK_VALUE_TYPE(u64) CHECK_VALUE_TYPE(u128) CHECK_VALUE_TYPE(u256)
    CHECK_VALUE_TYPE(f32) CHECK_VALUE_TYPE(f64)
#undef CHECK_VALUE_TYPE
    return true;
}
static bool numeric_failed_store(void) {
    Y*y=calloc(1,sizeof(*y));if(!y)return false;
    if(setjmp(y->failure)) {
        YBinding *target=y_find(y->globals,"target"),*array=y_find(y->globals,"values");
        bool ok=strstr(y->error,"division by zero") && y_cell_value(target->cell).real==5.0 &&
            y_item_value(y_cell_value(array->cell).aggregate,0).real==5.0;
        y_destroy(y);free(y);return ok;
    }
    y_init(y);y->current=y->globals=y_env(y,y->prelude,"<numeric-writeback>.y0");
    const char *source="f64 target=2.0;f64[1] values=[1.0];"
        "fn divide(f64 x) f64{return 1.0/x;}"
        "target+=3.0;values[0]+=4.0;target+=divide(0.0);";
    YNode *tree=y_parse(y,(YText){(char*)source,strlen(source)},"<numeric-writeback>.y0");
    y_check(y,tree,y->globals);y_exec(y,tree);y_destroy(y);free(y);return false;
}

static bool exercise(bool bounded) {
    Y *y=calloc(1,sizeof(*y));
    if(!y) return false;
    if(setjmp(y->failure)) {
        bool stopped=bounded && strstr(y->error,"execution step limit exceeded") && y->steps==65;
        y_destroy(y);free(y);return stopped;
    }
    y_init(y);
    y->current=y->globals=y_env(y,y->prelude,"<scalar-vm>.y0");
    if(bounded) y->step_limit=64;
    const char *source="i32 count; while(count<10000){count+=1;}";
    YNode *tree=y_parse(y,(YText){(char *)source,strlen(source)},"<scalar-vm>.y0");
    y_check(y,tree,y->globals);y_exec(y,tree);
    YBinding *count=y_find(y->globals,"count");
    bool finished=!bounded && count && count->cell && !y_int_compare(y_cell_value(count->cell).integer,y_int(10000));
    y_destroy(y);free(y);return finished;
}
static bool packed_writeback(bool fail) {
    Y*y=calloc(1,sizeof(*y));if(!y)return false;
    if(setjmp(y->failure)) {
        YBinding*b=y_find(y->globals,"values");YAggregate*a=y_cell_value(b->cell).aggregate;
        bool ok=fail&&strstr(y->error,"packed writeback test")&&!y->scalar_context&&
            y_item_integer(a,0)==-7&&!y_int_compare(y_item_value(a,0).integer,y_int(-7))&&
            y_item_integer(a,2)==2147483647&&!y_int_compare(y_item_value(a,2).integer,y_int(2147483647));
        y_destroy(y);free(y);return ok;
    }
    y_init(y);y->current=y->globals=y_env(y,y->prelude,"<packed>.y0");
    const char*source="i32[3] values;";
    YNode*tree=y_parse(y,(YText){(char*)source,strlen(source)},"<packed>.y0");y_check(y,tree,y->globals);y_exec(y,tree);
    YBinding*b=y_find(y->globals,"values");YScalarPlan plan={0};y_push(y,&plan.symbols,b);plan.registers=1;
    YCScalar context;y_c_scalar_begin(y,&plan,&context);
    int64_t numbers[3]={0};YCPacked packed={NULL,numbers,0};context.packed=&packed;context.packed_count=1;
    y_c_scalar_pack_load(&context,&packed,0,tree,3);numbers[0]=-7;numbers[2]=2147483647;
    if(fail)y_fail(y,(YLoc){0},"packed writeback test");
    y_c_scalar_finish(&context);YAggregate*a=y_cell_value(b->cell).aggregate;
    bool ok=!y->scalar_context&&y_item_integer(a,0)==-7&&!y_int_compare(y_item_value(a,0).integer,y_int(-7))&&
        !y_int_compare(y_item_value(a,2).integer,y_int(2147483647));
    y_destroy(y);free(y);return ok;
}
static bool interpreter_writeback(bool bounds) {
    Y*y=calloc(1,sizeof(*y));if(!y)return false;
    if(setjmp(y->failure)) {
        YBinding*n=y_find(y->globals,"number"),*v=y_find(y->globals,"values");YAggregate*a=y_cell_value(v->cell).aggregate;
        bool ok=!y->scalar_context&&strstr(y->error,bounds?"array index out of bounds":"overflow")&&
            !y_int_compare(y_cell_value(n->cell).integer,y_int(bounds?8:127))&&
            !y_int_compare(y_item_value(a,0).integer,y_int(bounds?4:11))&&
            !y_int_compare(y_item_value(a,1).integer,y_int(bounds?6:0));
        y_destroy(y);free(y);return ok;
    }
    y_init(y);y->current=y->globals=y_env(y,y->prelude,"<writeback>.y0");
    const char*source=bounds?"i32 number=4;i32[2] values;i32 i;while(i<3){values[i]=number;number+=2;i+=1;}":
        "i8 number=i8(127);i32[2] values;values[0]=11;while(true){number+=i8(1);}";
    YNode*tree=y_parse(y,(YText){(char*)source,strlen(source)},"<writeback>.y0");y_check(y,tree,y->globals);y_exec(y,tree);
    y_destroy(y);free(y);return false;
}
static bool raw_array_storage(void) {
    Y *y=calloc(1,sizeof(*y));if(!y)return false;
    if(setjmp(y->failure)){fprintf(stderr,"raw storage: %s\n",y->error);y_destroy(y);free(y);return false;}
    y_init(y);
    const char *types[]={"i8","i16","i32","i64","i128","i256","u8","u16","u32","u64","u128","u256","f32","f64","bool","char","str"};
    bool ok=true;
    for(size_t k=0;k<sizeof(types)/sizeof(*types);++k){
        YType *type=y_type(y,types[k]);YAggregate a={0};y_array_init(y,&a,type,35);
        ok=ok && !a.items && a.element_size==y_storage_size(type) && a.capacity==35;
        YValue v=y_default(y,type);
        if(type->kind==Y_INT)v.integer=y_int(type->sign?-7:7);
        if(type->kind==Y_FLOAT)v.real=1.25;
        if(type->kind==Y_BOOL)v.boolean=true;
        if(type->kind==Y_CHAR)v.character=0x4e2d;
        if(type->kind==Y_STR)v.text=(YText){"value",5};
        y_item_set(y,&a,17,v);ok=ok && y_equal(y,v,y_item_value(&a,17)) && !a.items;
        if(type->kind==Y_BOOL || (type->kind==Y_INT && type->bits<=32)){
            y_item_integer_set(&a,17,type->kind==Y_BOOL?1:type->sign?-7:7);
            ok=ok && y_equal(y,v,y_item_value(&a,17)) && !a.items;
        }
        YCell *position=y_item(y,&a,17);y_cell_set(y,position,v);
        ok=ok && position->storage==&a && position->index==17 && y_equal(y,v,y_item_value(&a,17));
    }
    YAggregate a={0};int64_t shape=0;a.rank=1;a.shape=&shape;
    y_array_init(y,&a,y_type(y,"i32"),0);
    YValue v=y_default(y,y_type(y,"i32"));v.integer=y_int(41);y_append(y,&a,v);
    YCell *position=y_item(y,&a,0);
    YAggregate *view=y_array_view(y,&a,0,1);
    for(size_t i=0;i<100;++i)y_append(y,&a,v);
    v.integer=y_int(42);y_write(y,position,v,(YLoc){0});
    ok=ok && y_item_integer(&a,0)==42 && y_item_integer(view,0)==42 && y_storage_alive(view);
    while(a.size)y_array_pop(y,&a,(YLoc){0});
    ok=ok && !position->alive && !y_storage_alive(view);
    y_append(y,&a,v);ok=ok && y_item(y,&a,0)!=position && !y_storage_alive(view);
    y->current=y->globals=y_env(y,y->prelude,"<raw-matrix>.y0");
    const char *program="f64[128,2] matrix;for(i32 i=0;i<128;i+=1){matrix[i,0]=f64(i);matrix[i,1]=matrix[i,0]*2.0;}assert(matrix[127,1]==254.0);str[2] words=[\"a\",\"b\"];assert(words[1]==\"b\");";
    YNode *tree=y_parse(y,(YText){(char*)program,strlen(program)},"<raw-matrix>.y0");
    y_check(y,tree,y->globals);y_exec(y,tree);
    YAggregate *matrix=y_cell_aggregate(y_find(y->globals,"matrix")->cell);
    ok=ok && matrix->element_size==sizeof(double) && !matrix->items;
    ok=ok && matrix->strides && matrix->strides[0]==2 && matrix->strides[1]==1;
    YAggregate empty={0};int64_t empty_shape[2]={0,3};empty.rank=2;empty.shape=empty_shape;
    y_array_init(y,&empty,y_type(y,"f64"),0);
    ok=ok && empty.strides[0]==3 && empty.strides[1]==1;
    ok=ok && !y_cell_aggregate(y_find(y->globals,"words")->cell)->items;
    y_destroy(y);free(y);return ok;
}
typedef struct {uint64_t steps;double total,element;int line;bool failed,region,plan;} NumericBudget;
static void disable_regions(YNode *n) {
    if(!n)return;n->numeric_region=false;
    disable_regions(n->a);disable_regions(n->b);disable_regions(n->c);
    disable_regions(n->first);disable_regions(n->second);disable_regions(n->third);
    YVec vectors[]={n->body,n->left,n->right};
    for(size_t i=0;i<sizeof(vectors)/sizeof(*vectors);++i)
        for(size_t j=0;j<vectors[i].size;++j)disable_regions(vectors[i].data[j]);
}
static NumericBudget numeric_budget_run(bool region,uint64_t limit) {
    volatile NumericBudget out={0};Y*y=calloc(1,sizeof(*y));
    if(!y){out.failed=true;return out;}
    if(setjmp(y->failure)) {
        out.failed=strstr(y->error,"execution step limit exceeded")!=NULL;
        out.line=y->error_loc.line;
    } else {
        y_init(y);y->current=y->globals=y_env(y,y->prelude,"<numeric-budget>.y0");
        const char *source="f64 total;\nf64[2,2] grid;\ni32 turns;\n"
            "while(turns<8){\nturns+=1;\nf64 x=sqrt(f64(turns));\ngrid[1,0]+=x;\n"
            "if(turns==3){continue;}\ntotal+=x;\n}";
        YNode *tree=y_parse(y,(YText){(char*)source,strlen(source)},"<numeric-budget>.y0");
        y_check(y,tree,y->globals);out.region=((YNode *)tree->body.data[3])->numeric_region;
        if(!region)disable_regions(tree);
        y->step_limit=limit;y_exec(y,tree);
    }
    out.steps=y->steps;
    out.plan=y->current->numeric_execution!=NULL;
    YBinding *total=y_find(y->globals,"total"),*grid=y_find(y->globals,"grid");
    if(total && total->cell)out.total=y_cell_real(total->cell);
    if(grid && grid->cell)out.element=y_item_real(y_cell_aggregate(grid->cell),2);
    y_destroy(y);free(y);return out;
}
static bool numeric_region_budget(void) {
    uint64_t limits[]={20,40,100,1000,UINT64_MAX};
    for(size_t i=0;i<sizeof(limits)/sizeof(*limits);++i) {
        NumericBudget a=numeric_budget_run(false,limits[i]),b=numeric_budget_run(true,limits[i]);
        if(a.failed!=(limits[i]<100) || !a.region || !b.region || a.failed!=b.failed || a.line!=b.line ||
           (limits[i]!=UINT64_MAX && a.steps!=b.steps) || a.total!=b.total || a.element!=b.element ||
           a.plan || b.plan!=(limits[i]==UINT64_MAX))return false;
    }
    return true;
}
int main(void) {
    bool ok=exercise(false)&&exercise(true)&&packed_writeback(false)&&packed_writeback(true)&&interpreter_writeback(false)&&interpreter_writeback(true)&&numeric_call_storage()&&all_value_call_storage()&&numeric_failed_store()&&raw_array_storage();
    ok=ok && numeric_region_budget();
    puts(ok?"28 scalar VM budget/writeback/storage checks passed":"scalar VM checks failed");return ok?0:1;
}
