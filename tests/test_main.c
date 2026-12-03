#include "yy.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_failed;
static int g_ran;

static void fail(const char *name, const char *detail) {
    fprintf(stderr, "FAIL %s: %s\n", name, detail ? detail : "");
    g_failed++;
    g_ran++;
}

static void pass(void) {
    g_ran++;
}

static void show_errors(const yy_error *e) {
    for (; e; e = e->next) {
        fprintf(stderr, "  %u:%u: %s\n", e->line, e->col, e->message ? e->message : "");
    }
}

static int has_msg(const yy_error *e, const char *msg) {
    for (; e; e = e->next) {
        if (e->message && strstr(e->message, msg)) {
            return 1;
        }
    }
    return 0;
}

static void expect_ok(const char *name, const char *src, const char *frag) {
    yy_result *r = yy_parse(name, src, strlen(src));
    char *dump;
    if (!r) {
        fail(name, "yy_parse returned NULL");
        return;
    }
    if (r->error_count) {
        fprintf(stderr, "FAIL %s: expected success\n", name);
        show_errors(r->errors);
        g_failed++;
        g_ran++;
        yy_result_free(r);
        return;
    }
    dump = yy_dump(r->root);
    if (frag && (!dump || !strstr(dump, frag))) {
        fprintf(stderr, "FAIL %s: dump missing '%s'\n", name, frag);
        if (dump) {
            fputs(dump, stderr);
        }
        g_failed++;
        g_ran++;
        free(dump);
        yy_result_free(r);
        return;
    }
    free(dump);
    yy_result_free(r);
    pass();
}

static void expect_ok_ordered(const char *name, const char *src, const char **frags) {
    yy_result *r = yy_parse(name, src, strlen(src));
    char *dump;
    const char *p;
    const char **f;
    if (!r) {
        fail(name, "yy_parse returned NULL");
        return;
    }
    if (r->error_count) {
        fprintf(stderr, "FAIL %s: expected success\n", name);
        show_errors(r->errors);
        g_failed++;
        g_ran++;
        yy_result_free(r);
        return;
    }
    dump = yy_dump(r->root);
    p = dump ? dump : "";
    for (f = frags; *f; f++) {
        const char *hit = strstr(p, *f);
        if (!hit) {
            fprintf(stderr, "FAIL %s: dump missing '%s'\n%s\n", name, *f, dump ? dump : "");
            g_failed++;
            g_ran++;
            free(dump);
            yy_result_free(r);
            return;
        }
        p = hit + strlen(*f);
    }
    free(dump);
    yy_result_free(r);
    pass();
}

static void expect_err(const char *name, const char *src, const char *msg) {
    yy_result *r = yy_parse(name, src, strlen(src));
    if (!r) {
        fail(name, "yy_parse returned NULL");
        return;
    }
    if (r->error_count == 0 || !has_msg(r->errors, msg)) {
        fprintf(stderr, "FAIL %s: expected error containing '%s'\n", name, msg);
        show_errors(r->errors);
        g_failed++;
        g_ran++;
        yy_result_free(r);
        return;
    }
    yy_result_free(r);
    pass();
}

static void expect_lex_tok(const char *name, const char *src, int nth, int kind, const char *text) {
    yy_lex_result *r = yy_lex(name, src, strlen(src));
    if (!r) {
        fail(name, "yy_lex returned NULL");
        return;
    }
    if (r->error_count) {
        fprintf(stderr, "FAIL %s: lexer errors\n", name);
        show_errors(r->errors);
        g_failed++;
        g_ran++;
        yy_lex_free(r);
        return;
    }
    if ((size_t)nth >= r->count || r->toks[nth].kind != kind) {
        fprintf(stderr, "FAIL %s: token %d kind %s\n", name, nth,
                (size_t)nth < r->count ? yy_tok_name(r->toks[nth].kind) : "eof");
        g_failed++;
        g_ran++;
        yy_lex_free(r);
        return;
    }
    if (text) {
        size_t n = strlen(text);
        if (!r->toks[nth].text || r->toks[nth].text_len != n ||
            memcmp(r->toks[nth].text, text, n) != 0) {
            fprintf(stderr, "FAIL %s: token text\n", name);
            g_failed++;
            g_ran++;
            yy_lex_free(r);
            return;
        }
    }
    yy_lex_free(r);
    pass();
}

static void expect_lex_err(const char *name, const char *src, const char *msg) {
    yy_lex_result *r = yy_lex(name, src, strlen(src));
    if (!r) {
        fail(name, "yy_lex returned NULL");
        return;
    }
    if (r->error_count == 0 || !has_msg(r->errors, msg)) {
        fprintf(stderr, "FAIL %s: expected lexer error '%s'\n", name, msg);
        show_errors(r->errors);
        g_failed++;
        g_ran++;
        yy_lex_free(r);
        return;
    }
    yy_lex_free(r);
    pass();
}

int main(void) {
    static const char *dim_order[] = {"(builtin i32)", "(int 10 3)", "(int 10 2)", NULL};
    static const char *prec_order[] = {"(binary +", "(binary *", NULL};
    static const char *ret_split[] = {"(return", "(expr", "(ident n)", NULL};

    expect_lex_tok("ident", "Point _count", 0, YY_IDENT, "Point");
    expect_lex_tok("place", "_ = 1", 0, YY_PLACE, NULL);
    expect_lex_tok("under-ident", "_count", 0, YY_IDENT, "_count");
    expect_lex_tok("dollar0", "$0", 0, YY_DOLLAR, "0");
    expect_lex_tok("dollar10", "$10", 0, YY_DOLLAR, "10");
    expect_lex_tok("dollar-hash", "$#", 0, YY_DOLLAR_COUNT, NULL);
    expect_lex_tok("int-us", "1_000", 0, YY_INT, "1000");
    expect_lex_tok("hex", "0xFF", 0, YY_INT, "FF");
    expect_lex_tok("bin", "0b1010", 0, YY_INT, "1010");
    expect_lex_tok("float", "1.0f32", 0, YY_FLOAT, "1.0f32");
    expect_lex_err("star-dollar", "$*", "$*");
    expect_lex_err("leading-zero", "$01", "leading zero");
    expect_lex_err("leading-zero-00", "$00", "leading zero");
    expect_lex_err("dollar-ident", "$name", "cannot start with '$'");
    expect_lex_err("arrow", "->", "->");
    expect_lex_err("plusplus", "++", "++");
    expect_lex_err("minusminus", "--", "--");
    expect_lex_err("us-trail", "1_", "invalid numeric");
    expect_lex_err("us-double", "1__0", "invalid numeric");
    expect_lex_err("us-lead", "0x_1", "invalid numeric");
    expect_lex_err("bad-escape", "\"\\q\"", "unknown escape");
    expect_lex_err("surrogate", "'\\u{D800}'", "scalar");
    expect_lex_err("two-char", "'ab'", "one scalar");
    expect_lex_err("nl-string", "\"a\nb\"", "newline in string");
    expect_lex_err("block-comment", "/* unterminated", "unterminated block comment");
    expect_lex_err("bom", "\xEF\xBB\xBF", "byte order mark");
    expect_lex_err("reserved-let", "let", "reserved word");
    expect_lex_tok("kw-not-ident", "struct", 0, YY_STRUCT, NULL);
    expect_lex_tok("empty-char", "''", 0, YY_CHAR, NULL);
    expect_lex_tok("nul-char", "'\\0'", 0, YY_CHAR, NULL);

    expect_ok("section-1",
              "struct Point {\n"
              "    i32 x;\n"
              "    i32 y;\n"
              "};\n"
              "fn dist2(Point p) {\n"
              "    return p.x * p.x + p.y * p.y;\n"
              "}\n"
              "Point p = Point{x: 1, y: 2};\n"
              "i32 d = dist2(p);\n",
              "(fn dist2");

    expect_ok("dollar-top",
              "str name = $0;\n"
              "u32 n = $#;\n"
              "str a = $1;\n"
              "str missing = $3;\n",
              "(dollar 3)");

    expect_ok("dollar-in-fn",
              "fn add(i32 x, i32 y) i32 {\n"
              "    return $1 + $2;\n"
              "}\n",
              "(dollar 2)");

    expect_err("dollar-past-formals",
               "fn bad() {\n"
               "    return $1;\n"
               "}\n",
               "outside this function");

    expect_err("assign-dollar",
               "fn add(i32 x, i32 y) i32 {\n"
               "    $1 = 3;\n"
               "    return x;\n"
               "}\n",
               "read-only");

    expect_err("assign-count", "$# = 1;\n", "read-only");
    expect_err("star", "str s = $*;\n", "$*");
    expect_err("dollar-01", "str s = $01;\n", "leading zero");
    expect_err("arrow-sig",
               "fn f(i32 x) -> i32 {\n"
               "    return x;\n"
               "}\n",
               "->");
    expect_err("plusplus",
               "fn f(i32 i) {\n"
               "    i++;\n"
               "}\n",
               "++");
    expect_err("half-paren",
               "fn half(i32 x) (i32) {\n"
               "    return x;\n"
               "}\n",
               "single result");
    expect_err("void-result",
               "fn show(i32 n) void {\n"
               "    return;\n"
               "}\n",
               "reserved word");
    expect_err("empty-results",
               "fn show(i32 n) () {\n"
               "    return;\n"
               "}\n",
               "empty '()'");
    expect_err("anon-struct", "struct { i32 x; i32 y; } p;\n", "requires a name");
    expect_err("struct-with-var", "struct Point { i32 x; i32 y; } p;\n", "expected ';'");
    expect_err("nested-fn",
               "fn outer() {\n"
               "    fn inner() {\n"
               "        return 1;\n"
               "    }\n"
               "}\n",
               "inside a function");
    expect_err("const-init", "const i32 limit;\n", "const variable requires");
    expect_err("else-after-newline",
               "fn f(bool c) {\n"
               "    if (c) {\n"
               "        c = false;\n"
               "    }\n"
               "    else {\n"
               "        c = true;\n"
               "    }\n"
               "}\n",
               "unexpected 'else'");
    expect_ok("braceless-else",
              "fn f(bool c) {\n"
              "    if (c)\n"
              "        c = false\n"
              "    else\n"
              "        c = true\n"
              "}\n",
              "(else");
    expect_ok("if-else-chain",
              "fn f(i32 n) {\n"
              "    if (n < 0) {\n"
              "        n = 0;\n"
              "    } else if (n > 10) {\n"
              "        n = 10;\n"
              "    } else {\n"
              "        n = n;\n"
              "    }\n"
              "}\n",
              "(binary <");
    expect_ok("for-c",
              "fn f() {\n"
              "    i32 sum = 0;\n"
              "    for (i32 i = 0; i < 10; i = i + 1) {\n"
              "        sum = sum + i;\n"
              "    }\n"
              "}\n",
              "(for");
    expect_ok("for-in",
              "fn f(i32[4] xs) {\n"
              "    i32 sum = 0;\n"
              "    for (i32 value in xs) { sum = sum + value; }\n"
              "    for (value in xs) { sum = sum + value; }\n"
              "    for (_ in xs) { sum = sum + 1; }\n"
              "}\n",
              "(for-in _");
    expect_ok("switch",
              "fn f(i32 n) i32 {\n"
              "    i32 kind = 0;\n"
              "    switch (n) {\n"
              "    case 1, 2:\n"
              "        kind = 1;\n"
              "    case 0:\n"
              "        kind = 0;\n"
              "    default:\n"
              "        kind = 2;\n"
              "    }\n"
              "    return kind;\n"
              "}\n",
              "(default");
    expect_err("switch-no-default",
               "fn f(i32 n) {\n"
               "    switch (n) {\n"
               "    case 1:\n"
               "        n = 1;\n"
               "    }\n"
               "}\n",
               "exactly one default");
    expect_ok_ordered("precedence",
                      "fn f(i32 a, i32 b, i32 c) i32 {\n"
                      "    return a + b * c;\n"
                      "}\n",
                      prec_order);
    expect_ok("ternary",
              "fn f(bool c, i32 a, i32 b) i32 {\n"
              "    return c ? a : b;\n"
              "}\n",
              "(ternary");
    expect_ok_ordered("return-newline",
                      "fn f(i32 n) {\n"
                      "    return\n"
                      "    n\n"
                      "}\n",
                      ret_split);
    expect_ok("newline-continues-expr",
              "fn f(i32 n, i32 m) i32 {\n"
              "    n = n +\n"
              "        m\n"
              "    return n\n"
              "}\n",
              "(ident m)");
    expect_ok("block-comment-keeps-expr",
              "fn f(i32 n) i32 {\n"
              "    n = 1 /*\n"
              "      + 2\n"
              "    */ + 3\n"
              "    return n\n"
              "}\n",
              "(int 10 3)");
    expect_ok("literals",
              "fn f() {\n"
              "    i32 n = 1_000;\n"
              "    i32 m = 0xFF;\n"
              "    i32 b = 0b1010;\n"
              "    f64 a = 1.0;\n"
              "    f32 c = 1.0f32;\n"
              "    char e = '';\n"
              "    char z = '\\0';\n"
              "    str s = \"hi\\n\";\n"
              "    bool t = true;\n"
              "    bool f2 = false;\n"
              "    i32 nilish = 0;\n"
              "}\n",
              "(char empty)");
    expect_ok("class-method-dtor",
              "class Node {\n"
              "    i32 value;\n"
              "    Node next;\n"
              "    fn set(i32 v) {\n"
              "        value = v;\n"
              "    }\n"
              "    ~Node() {\n"
              "        value = 0;\n"
              "    }\n"
              "};\n"
              "Node head = new(value: 1);\n"
              "Node other = new Node(value: 2);\n",
              "(dtor Node");
    expect_ok("using-and-fn-type",
              "using Meters = i32;\n"
              "using BinOp = fn(i32, i32) i32;\n"
              "fn(i32) action;\n"
              "fn(i32, i32) i32 plus;\n",
              "(fn-type");
    expect_ok("imports",
              "import math;\n"
              "import io/console;\n"
              "import bigpanda/console as bcon;\n"
              "import \"my libs/cool console\" as cool;\n"
              "import \"io/console\";\n"
              "import ./math;\n"
              "import ../util as util;\n",
              "rel-parent");
    expect_err("import-needs-as", "import \"my libs/cool console\";\n", "requires 'as'");
    expect_ok("multi-assign",
              "fn ordered(i32 a, i32 b) (i32, i32) {\n"
              "    return b, a;\n"
              "}\n"
              "fn g() {\n"
              "    i32 a = 1;\n"
              "    i32 b = 2;\n"
              "    a, b = b, a;\n"
              "    a, _ = ordered(a, b);\n"
              "}\n",
              "(place)");
    expect_ok("default-dollar-is-script",
              "fn greet(str s = $1) {\n"
              "}\n"
              "fn draw(i32 x, i32 s = $1) {\n"
              "}\n",
              "(default");
    expect_err("default-order",
               "fn bad(i32 a = 1, i32 b) {\n"
               "}\n",
               "without a default");
    expect_err("unary-star", "fn f(i32 n) { n = *n; }\n", "unary '*'");
    expect_err("unary-amp", "fn f(i32 n) { n = &n; }\n", "unary '&'");
    expect_err("break-outside", "fn f() { break; }\n", "outside a loop");
    expect_err("this-outside", "fn f() { return this; }\n", "'this' is only valid");
    expect_ok("this-method",
              "class A {\n"
              "    fn me() A {\n"
              "        return this;\n"
              "    }\n"
              "};\n",
              "(this)");
    expect_ok("sizeof-array",
              "fn f() u64 {\n"
              "    return sizeof(i32[3]);\n"
              "}\n",
              "(sizeof");
    expect_ok_ordered("array-dims",
                      "fn f() {\n"
                      "    i32[2][3] m;\n"
                      "}\n",
                      dim_order);
    expect_ok("casts-and-index",
              "fn f(i32 n) i64 {\n"
              "    i32[] xs = [1, 2, 3];\n"
              "    i32 z = xs[u32(0)];\n"
              "    return i64(n);\n"
              "}\n",
              "(cast");
    expect_err("dup-field",
               "struct S {\n"
               "    i32 x;\n"
               "    i32 x;\n"
               "};\n",
               "duplicate field");
    expect_err("dtor-name",
               "class A {\n"
               "    ~B() {\n"
               "    }\n"
               "};\n",
               "destructor name");
    expect_ok("compound",
              "fn f(i32 n) i32 {\n"
              "    n += 1;\n"
              "    n <<= 2;\n"
              "    return n;\n"
              "}\n",
              "(assign +=");
    expect_ok("logic-and-shift",
              "fn f(i32 n) bool {\n"
              "    return n != 0 && 10 / n > 1 || false;\n"
              "}\n",
              "(binary ||");
    expect_ok("qualified-type",
              "fn f(math.Vec v) {\n"
              "}\n",
              "math Vec");
    expect_ok("builtin-decl-across-newline", "i32\nn = 1\n", "(var n");
    expect_ok("name-newline-is-two-stmts",
              "Point\n"
              "p = 1\n",
              "(ident Point)");
    expect_ok("call-across-newline",
              "fn f() {\n"
              "    draw(\n"
              "        board\n"
              "    )\n"
              "}\n",
              "(ident board)");
    expect_err("qualified-dollar", "fn f() { return math.$1; }\n", "cannot be qualified");
    expect_err("placeholder-read", "fn f() { return _; }\n", "cannot be read");
    expect_ok("placeholder-assign", "fn f(i32 n) { _ = n; }\n", "(place)");
    expect_err("dup-param", "fn f(i32 x, i32 x) {}\n", "duplicate parameter");
    expect_err("param-vs-field",
               "class A {\n"
               "    i32 value;\n"
               "    fn set(i32 value) {}\n"
               "};\n",
               "same name as a field");
    expect_ok("nested-type",
              "class Node {\n"
              "    class _Link {\n"
              "        Node n;\n"
              "    };\n"
              "    _Link link;\n"
              "};\n",
              "(class _Link");
    expect_ok("struct-method",
              "struct Point {\n"
              "    i32 x;\n"
              "    i32 y;\n"
              "    fn sum() i32 {\n"
              "        return x + y;\n"
              "    }\n"
              "};\n",
              "(fn sum");
    expect_ok("unicode-string", "str s = \"\xe4\xb8\xad\";\n", "(string");
    expect_ok("empty-file", "", "(module");
    expect_err("mismatch-assign", "fn f() { i32 a = 1; i32 b = 2; a, b = a; }\n",
               "left-hand values");

    if (g_failed) {
        fprintf(stderr, "%d failed, %d ran\n", g_failed, g_ran);
        return 1;
    }
    printf("%d tests passed\n", g_ran);
    return 0;
}
