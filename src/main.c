#include "yy.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char *read_file(const char *path, size_t *out_len) {
    FILE *f = fopen(path, "rb");
    char *buf;
    long sz;
    size_t n;
    if (!f) {
        fprintf(stderr, "cannot open %s\n", path);
        return NULL;
    }
    if (fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        return NULL;
    }
    sz = ftell(f);
    if (sz < 0) {
        fclose(f);
        return NULL;
    }
    if (fseek(f, 0, SEEK_SET) != 0) {
        fclose(f);
        return NULL;
    }
    buf = (char *)malloc((size_t)sz + 1);
    if (!buf) {
        fclose(f);
        return NULL;
    }
    n = fread(buf, 1, (size_t)sz, f);
    fclose(f);
    buf[n] = '\0';
    *out_len = n;
    return buf;
}

static void print_errors(const yy_error *e) {
    for (; e; e = e->next) {
        fprintf(stderr, "%u:%u: %s\n", e->line, e->col, e->message ? e->message : "");
    }
}

static int usage(void) {
    fprintf(stderr, "usage: yy0-parse [--lex] file.yy\n");
    return 2;
}

int main(int argc, char **argv) {
    int lex_only = 0;
    const char *path;
    char *src;
    size_t len = 0;
    if (argc == 3 && strcmp(argv[1], "--lex") == 0) {
        lex_only = 1;
        path = argv[2];
    } else if (argc == 2) {
        path = argv[1];
    } else {
        return usage();
    }
    src = read_file(path, &len);
    if (!src) {
        return 1;
    }
    if (lex_only) {
        yy_lex_result *lr = yy_lex(path, src, len);
        size_t i;
        if (!lr) {
            free(src);
            return 1;
        }
        for (i = 0; i < lr->count; i++) {
            yy_tok_info *t = &lr->toks[i];
            if (t->kind == YY_EOF) {
                break;
            }
            printf("%u:%u %s", t->line, t->col, yy_tok_name(t->kind));
            if (t->text && t->text_len) {
                printf(" %.*s", (int)t->text_len, t->text);
            } else if (t->kind == YY_CHAR && t->aux) {
                printf(" empty");
            } else if (t->kind == YY_CHAR && t->has_uval) {
                printf(" U+%04X", (unsigned)t->uval);
            }
            printf("\n");
        }
        print_errors(lr->errors);
        {
            int rc = lr->error_count ? 1 : 0;
            yy_lex_free(lr);
            free(src);
            return rc;
        }
    }
    {
        yy_result *r = yy_parse(path, src, len);
        char *dump;
        int rc;
        if (!r) {
            free(src);
            return 1;
        }
        if (r->error_count == 0) {
            dump = yy_dump(r->root);
            if (dump) {
                fputs(dump, stdout);
                free(dump);
            }
        } else {
            print_errors(r->errors);
        }
        rc = r->error_count ? 1 : 0;
        yy_result_free(r);
        free(src);
        return rc;
    }
}
