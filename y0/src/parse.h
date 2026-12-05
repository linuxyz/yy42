#ifndef YY_PARSE_H
#define YY_PARSE_H

#include "type.h"

/* Parse a module body into m->stmts. Returns 0 if no errors were recorded. */
int parse_module(Module *m, const char *src, size_t n);

#endif
