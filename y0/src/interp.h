#ifndef YY_INTERP_H
#define YY_INTERP_H

#include "sema.h"

/* Run a compiled program. Returns the process status (0 or 1). */
int yy_exec(Prog *pg, char **args, int nargs);

#endif
