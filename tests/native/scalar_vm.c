#include "yy42.h"
#include <stdlib.h>
#include <string.h>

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
    bool finished=!bounded && count && count->cell && !y_int_compare(count->cell->value.integer,y_int(10000));
    y_destroy(y);free(y);return finished;
}
int main(void) {
    bool ok=exercise(false) && exercise(true);
    puts(ok?"2 scalar VM budget checks passed":"scalar VM budget checks failed");return ok?0:1;
}
