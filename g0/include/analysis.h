#ifndef Y1_ANALYSIS_H
#define Y1_ANALYSIS_H
#include "yy42.h"

typedef struct {
    const char *path; /* Absolute, normalized filesystem path. */
    YText text; /* Editor snapshots are UTF-8, regardless of the file's coding declaration. */
} YSourceDocument;

typedef struct {
    const char *path, *code, *message;
    bool warning;
    int line, column, end_line, end_column; /* Zero-based UTF-16, end exclusive. */
} YDiagnostic;

typedef void (*YDiagnosticSink)(void *data, const YDiagnostic *);

/* The sink receives borrowed strings, valid only during the call.
   Returns 0 on success, 1 after a fatal diagnostic, and -1 on allocation failure. */
int y_analyze(const char *entry, const char *stdlib, const YSourceDocument *, size_t,
              YDiagnosticSink, void *data);

YNode *y_check_file(Y *, const char *path);
YText y_load_source(Y *, const char *path);
const char *y_source_path(Y *, const char *path);
bool y_source_exists(Y *, const char *path);
void y_analysis_lines(Y *, const char *path, const uint32_t *scalars, size_t count);
void y_analysis_token(Y *, YLoc, int end_line, int end_column);
void y_warn(Y *, YLoc, const char *format, ...);

#endif
