#ifndef Y1_AOT_H
#define Y1_AOT_H
#define Y1_AOT_ABI 2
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
int y_compiler_cli(int,char **);
#endif
