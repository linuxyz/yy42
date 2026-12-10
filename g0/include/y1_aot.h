#ifndef Y1_AOT_H
#define Y1_AOT_H
#define Y1_AOT_ABI 11
#define Y1_AOT_JOIN_INNER(a,b) a##b
#define Y1_AOT_JOIN(a,b) Y1_AOT_JOIN_INNER(a,b)
#define Y1_AOT_ABI_LINK Y1_AOT_JOIN(y_c_abi_,Y1_AOT_ABI)
void Y1_AOT_ABI_LINK(void);
#include "yy42.h"
void y_native_configuration(Y *,const char *);
#include "y1_std.h"
#include "scalar_plan.h"
#include "builtins.h"
#include <string.h>
#include <stdlib.h>
#include <math.h>
enum { Y_CHECK_OVERFLOW=1, Y_CHECK_DIVISION=2, Y_CHECK_SHIFT=4,
       Y_CHECK_BOUNDS=8, Y_CHECK_SHAPE=16, Y_CHECK_NIL=32,
       Y_CHECK_LIFETIME=64, Y_CHECK_DUPLICATE=128, Y_CHECK_FINITE=256,
       Y_CHECK_ALL=511 };
const YBuiltin *y_builtin_spec(const char *);
YBinding *y_c_binding(Y *,YNode *);
YValue y_c_read(Y *,YCell *,YLoc);
bool y_c_truth(Y *,YValue,YLoc);
bool y_c_condition(Y *,YNode *);
YValue y_c_boolean(Y *,bool);
YValue y_c_integer(Y *,YInt,YType *,YLoc);
YValue y_c_arithmetic(Y *,const char *,YValue,YValue,YType *,YLoc);
bool y_c_same_location(YCell *,YCell *);
YCell *y_c_each_cell(Y *,YNode *);
void y_c_scalar_begin(Y *,YScalarPlan *,YCScalar *);
void y_c_scalar_finish(YCScalar *);
void y_c_scalar_check(YCScalar *,size_t,bool,YLoc);
void y_c_scalar_write(YCScalar *,YCell *,int64_t,YLoc);
void y_c_scalar_init(YCScalar *,YNode *,uint16_t,int64_t,bool);
YAggregate *y_c_scalar_array(YCScalar *,uint16_t,YNode *);
int64_t y_c_scalar_read(YCScalar *,YCell *,YLoc);
void y_c_scalar_pack_load(YCScalar *,YCPacked *,uint16_t,YNode *,size_t);
void y_c_scalar_pack_flush(YCPacked *);
/* Numeric regions contain no user calls or shape changes. Keep their common
   cell/cache paths visible to the C optimizer; cold alias/error paths retain
   the shared runtime checks and dirty cells still flush on failure. */
static inline YAggregate *y_c_scalar_cached_array(YCScalar*c,uint16_t symbol,YNode*site){
    YAggregate*array=c->arrays[symbol];
    return array?array:y_c_scalar_array(c,symbol,site);
}
static inline void y_c_scalar_fast_check(YCScalar*c,size_t reg,bool write,YLoc loc){
    YCell*cell=c->cells[reg];
    if(cell&&cell->alive&&!cell->alias&&(!write||!cell->readonly))return;
    y_c_scalar_check(c,reg,write,loc);
}
static inline int64_t y_c_scalar_fast_read(YCScalar*c,YCell*cell,YLoc loc){
    if(cell&&cell->alive&&!cell->alias)return y_cell_integer(cell);
    return y_c_scalar_read(c,cell,loc);
}
static inline void y_c_scalar_fast_write(YCScalar*c,YCell*cell,int64_t value,YLoc loc){
    if(!cell||!cell->alive||cell->readonly||cell->alias){y_c_scalar_write(c,cell,value,loc);return;}
    /* Array reads and other views access the shared typed buffer immediately.
       Only standalone scalar cells may defer their raw storage writeback. */
    if(cell->storage){y_cell_scalar(cell,value);return;}
    if(!cell->scalar_dirty){y_push(c->y,c->dirty,cell);cell->scalar_dirty=true;}
    cell->scalar=value;
}
/* A declaration can execute repeatedly inside a loop. Reusing its own live
   scalar cell is initialization, including for a const local, not assignment. */
static inline void y_c_scalar_fast_init(YCScalar*c,YNode*site,uint16_t symbol,int64_t value){
    YCell*cell=c->bindings[symbol]->cell;
    if(!cell||!cell->alive||cell->alias){y_c_scalar_init(c,site,symbol,value,false);return;}
    if(!cell->scalar_dirty){y_push(c->y,c->dirty,cell);cell->scalar_dirty=true;}
    cell->scalar=value;c->cells[symbol]=cell;c->values[symbol]=value;c->arrays[symbol]=NULL;
}
int y_compiler_cli(int,char **);
/* Cold entry/first-use adapters for generated typed numeric code. */
static inline YBinding *y_c_raw_binding(Y*y,YBinding*b){
    return y->active && b->scope==y->active->scope?y->current->bindings.data[b->slot_index]:b;
}
static inline YCell *y_c_raw_slot(Y*y,YBinding*b,bool write,YLoc loc){
    YCell*c=b->cell;
    while(c && c->alias)c=c->alias;
    if(!y_cell_alive(c))y_fail(y,loc,"invalidated interior binding");
    if(write && c->readonly)y_fail(y,loc,"write through const binding");
    return c;
}
static inline YCell *y_c_raw_init(Y*y,YBinding*b,YType*t,bool readonly){
    YCell*c=b->cell;
    if(!c || !c->alive || c->alias){
        c=y_local_cell(y,b,y_default(y,t),readonly);b->cell=c;
        if(y->active)y_push(y,&y->current->owned,c);
    }
    return c;
}
static inline YAggregate *y_c_raw_array(Y*y,YBinding*b,bool write,YLoc loc){
    YAggregate*a=y_cell_aggregate(y_c_raw_slot(y,b,write,loc));
    if(!y_storage_alive(a))y_fail(y,loc,"invalidated interior binding");
    return a;
}
#endif
