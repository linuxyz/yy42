#include "interp.h"
#include "intv.h"

#include <string.h>

static void usage(void) {
    fprintf(stderr, "usage: yy0 file.y0 [args...]\n");
    fprintf(stderr, "       yy0 file.y1 [args...]\n");
    fprintf(stderr, "       yy0 --selftest\n");
}

int main(int argc, char **argv) {
    if (argc >= 2 && strcmp(argv[1], "--selftest") == 0) {
        return intv_selftest();
    }
    if (argc < 2 || strcmp(argv[1], "-h") == 0 || strcmp(argv[1], "--help") == 0) {
        usage();
        return argc < 2 ? 1 : 0;
    }
    Prog pg;
    memset(&pg, 0, sizeof pg);
    int bad = yy_compile(&pg, argv[1]);
    int rc = 1;
    if (!bad) {
        rc = yy_exec(&pg, argv + 2, argc - 2);
    }
    for (int i = 0; i < pg.nmods; i++) {
        arena_free(&pg.mods[i]->arena);
    }
    ymem_shutdown();
    return bad ? 1 : rc;
}
