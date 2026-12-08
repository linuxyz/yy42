#ifndef Y1_SCALAR_PLAN_H
#define Y1_SCALAR_PLAN_H
#include "yy42.h"
enum { IR_READ_SYMBOL, IR_MOVE, IR_BINARY, IR_NEG, IR_NOT, IR_BITNOT, IR_CAST,
       IR_CHECK, IR_INIT, IR_INIT_ARRAY, IR_STORE, IR_BASE, IR_GET,
       IR_LOCATE, IR_LOCATE_SLOW, IR_LOAD_LOCATION, IR_STORE_LOCATION,
       IR_LENGTH, IR_JUMP, IR_ZERO, IR_NONZERO, IR_RETURN };
typedef struct {
    unsigned char op, arithmetic;
    uint16_t out, a, b;
    int64_t immediate;
    YNode *site;
} YScalarInstruction;
typedef struct { uint16_t reg; int64_t value; } YScalarConstant;
struct YScalarPlan {
    YScalarInstruction *code;
    size_t count, capacity, registers;
    YVec symbols, constants, returns;
    bool failed;
    bool *private_scalars;
    size_t *packed_sizes, packed_total;
};
/* Private fixed arrays created inside a call-free native region can use dense
   C storage. The context keeps it visible to error unwinding until writeback. */
struct YCPacked { YAggregate *storage; int64_t *values; size_t size; };
struct YCNumber { YCell *cell; int64_t *value; };
typedef struct YCScalar {
    Y *y;YScalarPlan *plan;int64_t *values;YCell **cells,**locations;YBinding **bindings;YAggregate **arrays;
    YVec *dirty;struct YCScalar *parent;
    YCPacked *packed;size_t packed_count;
    YCNumber *numbers;size_t number_count;
} YCScalar;
#endif
