#include "yy42.h"
YInt y_int(int64_t value) { return y1_int(value); }
bool y_int_zero(YInt value) { return y1_int_zero(value); }
int y_int_compare(YInt a,YInt b) { return y1_int_compare(a,b); }
bool y_int_fits(YInt value,int bits,bool sign) { return y1_int_fits(value,bits,sign); }
double y_int_real(YInt value) { return y1_int_real(value); }
YInt y_int_op(Y *y,const char *op,YInt a,YInt b,YLoc loc) {
    YInt out; y_runtime_check(y,y1_int_op(y_runtime(y),op,a,b,&out),loc); return out;
}
YInt y_int_parse(Y *y,YText text,YLoc loc) {
    YInt out; y_runtime_check(y,y1_int_parse(y_runtime(y),(Y1String){text.data,text.size},&out),loc); return out;
}
YInt y_int_from_real(Y *y,double value,YLoc loc) {
    YInt out; y_runtime_check(y,y1_int_from_real(y_runtime(y),value,&out),loc); return out;
}
YText y_int_text(Y *y,YInt value) {
    Y1String out; y_runtime_check(y,y1_int_text(y_runtime(y),value,&out),(YLoc){0});
    return (YText){(char *)out.data,out.size};
}
