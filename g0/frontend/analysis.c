#include "analysis.h"
#include "platform.h"
#include "y1_std.h"
#include <stdarg.h>
#include <stdlib.h>

typedef struct {
    const char *path;
    YText text;
    size_t *starts;
    size_t count;
} SourceLines;

typedef struct {
    YLoc start;
    int end_line, end_column;
} SourceToken;

struct YAnalysis {
    const YSourceDocument *documents;
    size_t count;
    YDiagnosticSink sink;
    void *data;
    YVec lines, tokens;
};

static const YSourceDocument *overlay(Y *y, const char *path) {
    if (!y->analysis || !y->analysis->count) return NULL;
    Y1String absolute;
    y_runtime_check(y, y1_fs_absolute(y_runtime(y), (Y1String){path, strlen(path)}, &absolute),
                    (YLoc){path, 1, 1});
    const YSourceDocument *match = NULL;
    for (size_t i = 0; i < y->analysis->count; ++i) {
        const YSourceDocument *document = &y->analysis->documents[i];
        if (!strcmp(document->path, absolute.data) || y_same_file(y, document->path, path)) {
            match = document;
            break;
        }
    }
    y1_free(y_runtime(y), (void *)absolute.data);
    return match;
}

const char *y_source_path(Y *y, const char *path) {
    const YSourceDocument *document = overlay(y, path);
    return document ? document->path : y_absolute_file(y, path);
}

bool y_source_exists(Y *y, const char *path) {
    if (overlay(y, path)) return true;
    FILE *file = y_open_file(y, (YText){(char *)path, strlen(path)}, "rb");
    if (!file) return false;
    fclose(file);
    return true;
}

YText y_load_source(Y *y, const char *path) {
    const YSourceDocument *document = overlay(y, path);
    if (document)
        return document->text;
    YText bytes = y_read(y, path);
    YText source = y_source(y, bytes, path);
    if (bytes.data != source.data)
        y1_free(y_runtime(y), bytes.data);
    return source;
}

YNode *y_check_file(Y *y, const char *path) {
    y->entry = y_source_path(y, path);
    YText source = y_load_source(y, y->entry);
    YNode *tree = y_parse(y, source, y->entry);
    if (!y->analysis)
        y1_free(y_runtime(y), source.data);
    y->current = y->globals = y_env(y, y->prelude, y->entry);
    y_check(y, tree, y->globals);
    return tree;
}

void y_analysis_lines(Y *y, const char *path, YText text) {
    if (!y->analysis) return;
    SourceLines *source = y_alloc(y, sizeof(*source));
    size_t lines = 1;
    for (size_t at = 0; at < text.size; ++at) {
        if (text.data[at] == '\n' ||
            (text.data[at] == '\r' && (at + 1 == text.size || text.data[at + 1] != '\n')))
            ++lines;
    }
    if (lines > SIZE_MAX / sizeof(*source->starts))
        y_fail(y, (YLoc){path, 1, 1}, "line table capacity overflow");
    *source = (SourceLines){path, text, y_alloc(y, lines * sizeof(*source->starts)), lines};
    size_t row = 1;
    for (size_t at = 0; at < text.size; ++at) {
        if (text.data[at] == '\n' ||
            (text.data[at] == '\r' && (at + 1 == text.size || text.data[at + 1] != '\n')))
            source->starts[row++] = at + 1;
    }
    y_push(y, &y->analysis->lines, source);
}

void y_analysis_token(Y *y, YLoc loc, int end_line, int end_column) {
    if (!y->analysis) return;
    SourceToken *token = y_alloc(y, sizeof(*token));
    *token = (SourceToken){loc, end_line, end_column};
    y_push(y, &y->analysis->tokens, token);
}

static int utf16_column(const SourceLines *source, int line, int column) {
    if (!source) return column > 0 ? column - 1 : 0;
    const unsigned char *data = (const unsigned char *)source->text.data;
    size_t size = source->text.size;
    if (line < 1 || (size_t)line > source->count)
        return 0;
    size_t at = source->starts[line - 1];
    int units = 0;
    for (int col = 1; at < size && data[at] != '\r' && data[at] != '\n' && col < column; ++col) {
        unsigned char byte = data[at++];
        units += byte >= 0xf0 && byte <= 0xf4 ? 2 : 1;
        while (at < size && (data[at] & 0xc0) == 0x80)
            ++at;
    }
    return units;
}

static void emit(Y *y, YLoc loc, bool warning, const char *message) {
    YAnalysis *analysis = y->analysis;
    const char *path = loc.file ? loc.file : y->entry;
    int line = loc.line > 0 ? loc.line : 1;
    int end_line = line, end_column = loc.column;
    const SourceLines *source = NULL;
    for (size_t i = 0; i < analysis->lines.size; ++i) {
        SourceLines *candidate = analysis->lines.data[i];
        if (!strcmp(candidate->path, path)) { source = candidate; break; }
    }
    for (size_t i = 0; i < analysis->tokens.size; ++i) {
        SourceToken *token = analysis->tokens.data[i];
        if (token->start.line == loc.line && token->start.column == loc.column &&
            !strcmp(token->start.file, path)) {
            end_line = token->end_line;
            end_column = token->end_column;
            break;
        }
    }
    char code[6] = "";
    if (strlen(message) >= 8 && message[0] == '[' && message[1] == (warning ? 'W' : 'E') &&
        strspn(message + 2, "0123456789") == 4 && message[6] == ']' && message[7] == ' ') {
        memcpy(code, message + 1, 5);
        message += 8;
    }
    YDiagnostic diagnostic = {path, code, message, warning,
        line - 1, utf16_column(source, line, loc.column),
        end_line - 1, utf16_column(source, end_line, end_column)};
    analysis->sink(analysis->data, &diagnostic);
}

void y_warn(Y *y, YLoc loc, const char *format, ...) {
    if (!y->warnings) return;
    va_list args;
    va_start(args, format);
    if (y->analysis) {
        char message[1024];
        vsnprintf(message, sizeof(message), format, args);
        emit(y, loc, true, message);
    } else {
        fprintf(stderr, "%s:%d:%d: warning: ", loc.file, loc.line, loc.column);
        vfprintf(stderr, format, args);
        fputc('\n', stderr);
    }
    va_end(args);
}

int y_analyze(const char *entry, const char *stdlib, const YSourceDocument *documents, size_t count,
              YDiagnosticSink sink, void *data) {
    Y *y = calloc(1, sizeof(*y));
    YAnalysis *analysis = calloc(1, sizeof(*analysis));
    if (!y || !analysis) {
        free(y);
        free(analysis);
        return -1;
    }
    *analysis = (YAnalysis){.documents=documents, .count=count, .sink=sink, .data=data};
    y->analysis = analysis;
    y->entry = entry;
    y->stdlib = stdlib;
    volatile int failed = 0;
    if (setjmp(y->failure)) {
        failed = 1;
        emit(y, y->error_loc, false, y->error);
    }
    else {
        y_init(y);
        y_check_file(y, entry);
    }
    y_destroy(y);
    free(analysis);
    free(y);
    return failed ? 1 : 0;
}
