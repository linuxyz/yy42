#ifndef YY_SEMA_H
#define YY_SEMA_H

#include "type.h"

typedef struct Prog {
    Module **mods;
    int nmods;
    char *syslib;
    char *entry_abs;
    Module *entry;
    int nerror;
} Prog;

/* Compile the entry file and every module it imports. 0 if no errors. */
int yy_compile(Prog *pg, const char *path);

#endif
