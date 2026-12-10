#include "yy42.h"
#include <string.h>
#include <stdlib.h>

static YToken *peek(Y *y, size_t n) {
    size_t i = y->cursor + n;
    return &y->tokens.data[i < y->tokens.size ? i : y->tokens.size - 1];
}
static bool spelling(YToken token, const char *text) {
    return token.kind != YT_STRING && token.kind != YT_CHARACTER &&
           y_text_eq(token.text, (YText){(char *)text, strlen(text)});
}
static bool at(Y *y, const char *s) {
    return spelling(*peek(y, 0), s);
}
static YToken take(Y *y) {
    YToken t = *peek(y, 0);
    if (y->cursor + 1 < y->tokens.size)
        ++y->cursor;
    return t;
}
static bool eat(Y *y, const char *s) {
    if (!at(y, s))
        return false;
    take(y);
    return true;
}
static YToken need(Y *y, const char *s) {
    if (!at(y, s)) {
        YToken *token = peek(y, 0);
        if (token->kind == YT_END)
            y_fail(y, token->loc, "[E0001] expected '%s' before end of file", s);
        int length = token->text.size < 100 ? (int)token->text.size : 100;
        y_fail(y, token->loc, "[E0001] expected '%s', got '%.*s'", s, length, token->text.data);
    }
    return take(y);
}
static void lines(Y *y) {
    while (peek(y, 0)->kind == YT_NEWLINE)
        take(y);
}
static void ending(Y *y) {
    if (eat(y, ";")) {
        lines(y);
        return;
    }
    if (peek(y, 0)->kind == YT_NEWLINE) {
        lines(y);
        return;
    }
    if (at(y, "}") || peek(y, 0)->kind == YT_END)
        return;
    y_fail(y, peek(y, 0)->loc, "[E0001] expected statement end; insert ';' or a newline");
}
static const char *identifier(Y *y) {
    YToken t = take(y);
    if (t.kind != YT_WORD || spelling(t, "_") || t.text.data[0] == '$')
        y_fail(y, t.loc, "expected identifier");
    static const char *reserved[] = {
        "and",    "async", "await",  "box",     "enum",    "from",  "goto",     "impl",   "let",
        "match",  "mut",   "or",     "pointer", "ptr",     "pub",   "ref",      "self",   "Self",
        "trait",  "union", "var",    "void",    "where",   "yield", "bool",     "char",   "str",
        "i8",     "i16",   "i32",    "i64",     "i128",    "i256",  "u8",       "u16",    "u32",
        "u64",    "u128",  "u256",   "f32",     "f64",     "true",  "false",    "nil",    "struct",
        "class",  "using", "fn",     "return",  "const",   "new",   "this",     "if",     "else",
        "while",  "for",   "switch", "case",    "default", "break", "continue", "import", "as",
        "extern", "sizeof"};
    for (size_t i = 0; i < sizeof(reserved) / sizeof(*reserved); ++i)
        if (spelling(t, reserved[i]))
            y_fail(y, t.loc, "reserved identifier: %s", reserved[i]);
    return y_string(y, t.text.data, t.text.size);
}
static YNode *node(Y *y, YNodeKind kind, YToken t) {
    YNode *n = y_alloc(y, sizeof(*n));
    n->kind = kind;
    n->token = t;
    if (kind != YN_LITERAL)
        n->token.text = (YText){"", 0};
    else if (t.kind == YT_WORD || t.kind == YT_NUMBER)
        n->token.text.data = y_string(y, t.text.data, t.text.size);
    n->field = -1;
    return n;
}
static YNode *expression(Y *, int);
static YNode *statement(Y *);
static YType *type(Y *);
static YVec results(Y *y) {
    YVec out = {0};
    if (eat(y, "(")) {
        y_push(y, &out, type(y));
        need(y, ",");
        do {
            y_push(y, &out, type(y));
        } while (eat(y, ",") && !at(y, ")"));
        need(y, ")");
    } else
        y_push(y, &out, type(y));
    return out;
}
static bool result_start(Y *y) {
    YToken *t = peek(y, 0);
    if (at(y, "(") || at(y, "fn"))
        return true;
    if (t->kind != YT_WORD)
        return false;
    char type_name[257];
    if (t->text.size >= sizeof(type_name))
        return false;
    memcpy(type_name, t->text.data, t->text.size);
    type_name[t->text.size] = 0;
    if (y_type(y, type_name))
        return true;
    return peek(y, 1)->kind == YT_WORD || spelling(*peek(y, 1), ".");
}
static YType *type(Y *y) {
    YType *base = y_alloc(y, sizeof(*base));
    if (eat(y, "(")) {
        base = type(y);
        need(y, ")");
    } else if (eat(y, "fn")) {
        base->kind = Y_FUNCTION;
        base->name = "fn";
        need(y, "(");
        lines(y);
        YVec ro = {0};
        if (!at(y, ")"))
            do {
                lines(y);
                bool *constant = y_alloc(y, sizeof(*constant));
                *constant = eat(y, "const");
                y_push(y, &ro, constant);
                y_push(y, &base->params, type(y));
                lines(y);
            } while (eat(y, ",") && !at(y, ")"));
        need(y, ")");
        base->readonly = y_alloc(y, base->params.size * sizeof(bool));
        for (size_t i = 0; i < ro.size; ++i)
            base->readonly[i] = *(bool *)ro.data[i];
        if (result_start(y))
            base->results = results(y);
    } else {
        YToken t = take(y);
        if (t.kind != YT_WORD)
            y_fail(y, t.loc, "expected type");
        base->name = y_string(y, t.text.data, t.text.size);
        while (eat(y, ".")) {
            const char *part = identifier(y);
            size_t a = strlen(base->name), b = strlen(part);
            char *name = y_alloc(y, a + b + 2);
            memcpy(name, base->name, a);
            name[a] = '.';
            memcpy(name + a + 1, part, b);
            base->name = name;
        }
    }
    YVec suffixes = {0};
    while (eat(y, "[")) {
        YType *a = y_alloc(y, sizeof(*a));
        a->kind = Y_ARRAY;
        lines(y);
        if (eat(y, "*")) {
            a->rank = 1;
            a->shape = y_alloc(y, sizeof(int64_t));
            a->shape[0] = -2;
            need(y, "]");
        } else if (eat(y, "]")) {
            a->rank = 1;
            a->shape = y_alloc(y, sizeof(int64_t));
            a->shape[0] = -1;
        } else if (at(y, ",")) {
            a->rank = 1;
            while (eat(y, ","))
                ++a->rank;
            a->shape = y_alloc(y, a->rank * sizeof(int64_t));
            for (size_t i = 0; i < a->rank; ++i)
                a->shape[i] = -1;
            need(y, "]");
        } else {
            do {
                lines(y);
                y_push(y, &a->dimensions, expression(y, 0));
                lines(y);
            } while (eat(y, ","));
            need(y, "]");
            a->rank = a->dimensions.size;
        }
        y_push(y, &suffixes, a);
    }
    for (size_t i = suffixes.size; i--;) {
        YType *a = suffixes.data[i];
        a->element = base;
        base = a;
    }
    return base;
}
static YVec expressions(Y *y, const char *end, YVec *labels) {
    YVec out = {0};
    lines(y);
    if (!at(y, end))
        do {
            lines(y);
            if (labels) {
                y_push(y, labels, (void *)identifier(y));
                need(y, ":");
            }
            y_push(y, &out, expression(y, 0));
            lines(y);
        } while (eat(y, ",") && !at(y, end));
    need(y, end);
    return out;
}
static YNode *primary(Y *y) {
    lines(y);
    YToken t = take(y);
    YNode *n = node(y, YN_LITERAL, t);
    if (t.kind == YT_NUMBER || t.kind == YT_STRING || t.kind == YT_CHARACTER ||
        spelling(t, "true") || spelling(t, "false") ||
        spelling(t, "nil"))
        return n;
    if (spelling(t, "(")) {
        n = expression(y, 0);
        need(y, ")");
        return n;
    }
    if (spelling(t, "[")) {
        n->kind = YN_ARRAY;
        n->body = expressions(y, "]", NULL);
        return n;
    }
    if (spelling(t, "new")) {
        n->kind = YN_NEW;
        if (!at(y, "("))
            n->syntax = type(y);
        need(y, "(");
        n->body = expressions(y, ")", &n->labels);
        return n;
    }
    if (spelling(t, "sizeof")) {
        n->kind = YN_SIZEOF;
        need(y, "(");
        n->syntax = type(y);
        need(y, ")");
        return n;
    }
    if (spelling(t, "+") || spelling(t, "-") || spelling(t, "!") ||
        spelling(t, "~") || spelling(t, "*")) {
        n->kind = YN_UNARY;
        n->op = t.text.data;
        n->a = expression(y, 13);
        return n;
    }
    if (t.kind != YT_WORD)
        y_fail(y, t.loc, "expected expression");
    n->kind = YN_NAME;
    n->name = y_string(y, t.text.data, t.text.size);
    if (at(y, "[") && spelling(*peek(y, 1), "*")) {
        --y->cursor;
        n->syntax = type(y);
        need(y, "(");
        n->kind = YN_CALL;
        n->body = expressions(y, ")", NULL);
        n->op = "cast";
    }
    return n;
}
static int precedence(const char *s) {
    static const char *ops[] = {"||", "&&", "|",  "^",  "&", "==", "!=", "<", "<=",
                                ">",  ">=", "<<", ">>", "+", "-",  "*",  "/", "%"};
    static const int levels[] = {1, 2, 3, 4, 5, 6, 6, 7, 7, 7, 7, 8, 8, 9, 9, 10, 10, 10};
    for (size_t i = 0; i < sizeof(ops) / sizeof(*ops); ++i)
        if (!strcmp(s, ops[i]))
            return levels[i];
    return -1;
}
static YNode *expression(Y *y, int minimum) {
    YNode *left = primary(y);
    for (;;) {
        YToken t = *peek(y, 0);
        if (at(y, "(") && minimum <= 14) {
            take(y);
            YNode *n = node(y, YN_CALL, t);
            n->a = left;
            n->body = expressions(y, ")", NULL);
            left = n;
            continue;
        }
        if (at(y, ".") && minimum <= 14) {
            take(y);
            YNode *n = node(y, YN_MEMBER, t);
            n->a = left;
            n->name = identifier(y);
            left = n;
            continue;
        }
        if (at(y, "[") && minimum <= 14) {
            take(y);
            YNode *n = node(y, YN_INDEX, t);
            n->a = left;
            lines(y);
            if (at(y, "]") || at(y, ",")) {
                n->op = "dimension";
                while (eat(y, ","))
                    y_push(y, &n->labels, n);
                need(y, "]");
            } else
                n->body = expressions(y, "]", NULL);
            left = n;
            continue;
        }
        if (at(y, "{") && minimum <= 14 && (left->kind == YN_NAME || left->kind == YN_MEMBER)) {
            take(y);
            YNode *n = node(y, YN_RECORD, t);
            n->a = left;
            n->body = expressions(y, "}", &n->labels);
            left = n;
            continue;
        }
        if (at(y, "?") && minimum <= 0) {
            take(y);
            YNode *n = node(y, YN_CONDITIONAL, t);
            n->a = left;
            n->b = expression(y, 0);
            need(y, ":");
            n->c = expression(y, 0);
            left = n;
            continue;
        }
        int level = t.kind == YT_SYMBOL ? precedence(t.text.data) : -1;
        if (level < minimum)
            break;
        take(y);
        YNode *n = node(y, YN_BINARY, t);
        n->op = t.text.data;
        n->a = left;
        n->b = expression(y, level + 1);
        left = n;
    }
    return left;
}
static YNode *block(Y *y) {
    YNode *n = node(y, YN_BLOCK, need(y, "{"));
    lines(y);
    while (!at(y, "}")) {
        if (peek(y, 0)->kind == YT_END)
            y_fail(y, peek(y, 0)->loc, "unterminated block");
        y_push(y, &n->body, statement(y));
        lines(y);
    }
    need(y, "}");
    return n;
}
static YNode *function(Y *y, bool external, const char *library) {
    YNode *n = node(y, YN_FUNCTION, need(y, "fn"));
    YFunction *f = y_alloc(y, sizeof(*f));
    n->function = f;
    f->loc = n->token.loc;
    f->name = identifier(y);
    f->external = external;
    f->library = library;
    need(y, "(");
    lines(y);
    if (!at(y, ")"))
        do {
            lines(y);
            YParam *p = y_alloc(y, sizeof(*p));
            p->loc = peek(y, 0)->loc;
            p->readonly = eat(y, "const");
            p->type = type(y);
            p->name = eat(y, "_") ? "_" : identifier(y);
            if (eat(y, "="))
                p->initial = expression(y, 0);
            y_push(y, &f->params, p);
            lines(y);
        } while (eat(y, ",") && !at(y, ")"));
    need(y, ")");
    if (!at(y, "{") && !at(y, ";") && peek(y, 0)->kind != YT_NEWLINE) {
        f->result_readonly = eat(y, "const");
        f->results = results(y);
        f->returns_position = eat(y, "&");
        if (f->result_readonly && !f->returns_position)
            y_fail(y, f->loc, "const result requires position return");
        if (f->returns_position && (f->results.size != 1 || external))
            y_fail(y, f->loc, "position return requires one language result");
    }
    if (external) {
        if (eat(y, "as")) {
            YToken symbol = take(y);
            if (symbol.kind != YT_STRING)
                y_fail(y, symbol.loc, "expected external symbol string");
            f->external_symbol = symbol.text.data;
        }
        ending(y);
    } else {
        lines(y);
        f->body = block(y);
    }
    return n;
}
static bool declaration(Y *y) {
    if (at(y, "const") || at(y, "fn"))
        return true;
    if (peek(y, 0)->kind != YT_WORD)
        return false;
    size_t i = 1;
    while (spelling(*peek(y, i), ".")) {
        i += 2;
    }
    while (spelling(*peek(y, i), "[")) {
        int depth = 1;
        ++i;
        while (depth && peek(y, i)->kind != YT_END) {
            if (spelling(*peek(y, i), "["))
                ++depth;
            if (spelling(*peek(y, i), "]"))
                --depth;
            ++i;
        }
    }
    return peek(y, i)->kind == YT_WORD;
}
static YNode *simple(Y *y, bool header) {
    YNode *n = node(y, YN_EMPTY, *peek(y, 0));
    if (declaration(y)) {
        n->kind = YN_VARIABLE;
        n->readonly = eat(y, "const");
        n->syntax = type(y);
        n->name = identifier(y);
        if (eat(y, "="))
            n->a = expression(y, 0);
    } else {
        y_push(y, &n->left, expression(y, 0));
        while (eat(y, ","))
            y_push(y, &n->left, expression(y, 0));
        const char *op = peek(y, 0)->kind == YT_SYMBOL ? peek(y, 0)->text.data : "";
        size_t z = strlen(op);
        if (!strcmp(op, "=") || z > 1 && op[z - 1] == '=' && strcmp(op, "==") && strcmp(op, "!=") &&
                                    strcmp(op, "<=") && strcmp(op, ">=")) {
            n->kind = YN_ASSIGN;
            n->op = take(y).text.data;
            y_push(y, &n->right, expression(y, 0));
            while (eat(y, ","))
                y_push(y, &n->right, expression(y, 0));
        } else {
            if (n->left.size != 1)
                y_fail(y, n->token.loc, "comma is not an expression");
            n->kind = YN_CALL;
            n->op = "statement";
            n->a = n->left.data[0];
        }
    }
    if (!header)
        ending(y);
    return n;
}
static YNode *statement(Y *y) {
    lines(y);
    YToken t = *peek(y, 0);
    YNode *n = node(y, YN_EMPTY, t);
    if (eat(y, ";"))
        return n;
    if (at(y, "{"))
        return block(y);
    if (at(y, "fn") && !spelling(*peek(y, 1), "("))
        return function(y, false, NULL);
    if (at(y, "struct") || at(y, "class") && spelling(*peek(y, 2), "{")) {
        take(y);
        n->kind = YN_TYPE;
        n->is_class = spelling(t, "class");
        n->name = identifier(y);
        need(y, "{");
        lines(y);
        while (!at(y, "}")) {
            if (eat(y, "~")) {
                YFunction *f = y_alloc(y, sizeof(*f));
                YNode *d = node(y, YN_FUNCTION, t);
                f->name = identifier(y);
                f->loc = t.loc;
                need(y, "(");
                need(y, ")");
                lines(y);
                f->body = block(y);
                d->function = f;
                d->op = "destructor";
                y_push(y, &n->body, d);
            } else
                y_push(y, &n->body, statement(y));
            lines(y);
        }
        need(y, "}");
        ending(y);
        return n;
    }
    if (eat(y, "using")) {
        n->kind = YN_ALIAS;
        n->name = identifier(y);
        need(y, "=");
        n->syntax = type(y);
        ending(y);
        return n;
    }
    if (eat(y, "extern")) {
        n->kind = YN_BLOCK;
        n->op = "extern";
        const char *lib = NULL;
        if (eat(y, "(")) {
            YToken l = take(y);
            if (l.kind != YT_STRING)
                y_fail(y, l.loc, "expected library string");
            lib = l.text.data;
            need(y, ")");
        }
        need(y, "{");
        lines(y);
        while (!at(y, "}")) {
            y_push(y, &n->body, function(y, true, lib));
            lines(y);
        }
        need(y, "}");
        eat(y, ";");
        return n;
    }
    if (eat(y, "import")) {
        n->kind = YN_IMPORT;
        if (peek(y, 0)->kind == YT_STRING)
            n->path = take(y).text.data;
        else {
            char *path = y_alloc(y, 4096);
            size_t size = 0;
            while (!at(y, ";") && !at(y, "as") && peek(y, 0)->kind != YT_NEWLINE &&
                   peek(y, 0)->kind != YT_END) {
                YToken part = take(y);
                if (size + part.text.size >= 4096)
                    y_fail(y, t.loc, "module path too long");
                memcpy(path + size, part.text.data, part.text.size);
                size += part.text.size;
            }
            n->path = path;
        }
        if (eat(y, "as"))
            n->name = identifier(y);
        else {
            const char *slash = strrchr(n->path, '/');
            n->name = slash ? slash + 1 : n->path;
        }
        ending(y);
        return n;
    }
    if (eat(y, "if")) {
        n->kind = YN_IF;
        need(y, "(");
        n->a = expression(y, 0);
        need(y, ")");
        lines(y);
        n->first = statement(y);
        lines(y);
        if (eat(y, "else")) {
            lines(y);
            n->second = statement(y);
        }
        return n;
    }
    if (eat(y, "while")) {
        n->kind = YN_WHILE;
        need(y, "(");
        n->a = expression(y, 0);
        need(y, ")");
        lines(y);
        n->first = statement(y);
        return n;
    }
    if (eat(y, "for")) {
        n->kind = YN_FOR;
        need(y, "(");
        lines(y);
        if (eat(y, "ref")) {
            n->ref_each = true;
            n->first = node(y, YN_VARIABLE, *peek(y, 0));
            n->first->name = identifier(y);
            if (!strcmp(n->first->name, "_")) y_fail(y, n->token.loc, "ref requires a binding name");
            if (!at(y, ":")) y_fail(y, n->token.loc, "expected ':' after ref binding");
        } else if (!at(y, ";"))
            n->first = simple(y, true);
        if (eat(y, ":")) {
            n->kind = YN_EACH;
            n->a = expression(y, 0);
            need(y, ")");
            lines(y);
            n->second = statement(y);
            return n;
        }
        need(y, ";");
        lines(y);
        if (!at(y, ";"))
            n->a = expression(y, 0);
        need(y, ";");
        lines(y);
        if (!at(y, ")"))
            n->third = simple(y, true);
        need(y, ")");
        lines(y);
        n->second = statement(y);
        return n;
    }
    if (eat(y, "switch")) {
        n->kind = YN_SWITCH;
        need(y, "(");
        n->a = expression(y, 0);
        need(y, ")");
        lines(y);
        need(y, "{");
        lines(y);
        while (!at(y, "}")) {
            YNode *arm = node(y, YN_BLOCK, *peek(y, 0));
            arm->fallback = eat(y, "default");
            if (!arm->fallback) {
                need(y, "case");
                y_push(y, &arm->labels, expression(y, 0));
                while (eat(y, ","))
                    y_push(y, &arm->labels, expression(y, 0));
            }
            need(y, ":");
            lines(y);
            while (!at(y, "case") && !at(y, "default") && !at(y, "}")) {
                y_push(y, &arm->body, statement(y));
                lines(y);
            }
            y_push(y, &n->arms, arm);
        }
        need(y, "}");
        return n;
    }
    if (eat(y, "return")) {
        n->kind = YN_RETURN;
        if (!at(y, ";") && !at(y, "}") && peek(y, 0)->kind != YT_NEWLINE) {
            bool grouped = false;
            if (at(y, "(")) {
                size_t i = 0;
                int depth = 0;
                do {
                    YToken next = *peek(y, i++);
                    if (spelling(next, "("))
                        ++depth;
                    else if (spelling(next, ")"))
                        --depth;
                    else if (spelling(next, ",") && depth == 1)
                        grouped = true;
                } while (depth && peek(y, i)->kind != YT_END);
            }
            if (grouped)
                take(y);
            y_push(y, &n->right, expression(y, 0));
            while (eat(y, ","))
                y_push(y, &n->right, expression(y, 0));
            if (grouped)
                need(y, ")");
        }
        ending(y);
        return n;
    }
    if (eat(y, "break") || eat(y, "continue")) {
        n->kind = spelling(t, "break") ? YN_BREAK : YN_CONTINUE;
        ending(y);
        return n;
    }
    return simple(y, false);
}
YNode *y_parse(Y *y, YText source, const char *file) {
    y_lex(y, source, file);
    YNode *root = node(y, YN_BLOCK, *peek(y, 0));
    lines(y);
    while (peek(y, 0)->kind != YT_END) {
        y_push(y, &root->body, statement(y));
        lines(y);
    }
    y1_free(y_runtime(y), y->tokens.data);
    y->tokens = (YTokenList){0};
    y1_free(y_runtime(y), y->lex_source);
    y->lex_source = NULL;
    return root;
}
