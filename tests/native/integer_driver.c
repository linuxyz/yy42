#include "yy42.h"
#include <stdlib.h>
#include <string.h>

int main(void){Y *y=calloc(1,sizeof(*y));if(!y)return 1;char op[32],first[180],second[180];while(scanf("%31s %179s %179s",op,first,second)==3){if(setjmp(y->failure)){printf("error:%s\n",y->error);continue;}bool an=first[0]=='-',bn=second[0]=='-';const char *a_text=first+(an?1:0),*b_text=second+(bn?1:0);YInt a=y_int_parse(y,(YText){(char*)a_text,strlen(a_text)},(YLoc){0}),b=y_int_parse(y,(YText){(char*)b_text,strlen(b_text)},(YLoc){0});a.negative=an&&!y_int_zero(a);b.negative=bn&&!y_int_zero(b);char operation[2]={op[0]=='b'?op[1]:op[0],0};YInt r=y_int_op(y,operation,a,b,(YLoc){0});YText text=y_int_text(y,r);fwrite(text.data,1,text.size,stdout);putchar('\n');}y_destroy(y);free(y);return 0;}
