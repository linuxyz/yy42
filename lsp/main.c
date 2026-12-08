#include "analysis.h"
#include "platform.h"
#include "y1_std.h"
#include "json.h"
#include <ctype.h>
#include <errno.h>
#include <stdlib.h>

enum { MAX_MESSAGE = 16 * 1024 * 1024 };

typedef struct Document {
    char *uri, *path, *text;
    size_t length;
    int version;
    struct Document *next;
} Document;

typedef struct Publication {
    char *uri;
    char **items;
    size_t count;
    bool has_version;
    int version;
    struct Publication *next;
} Publication;

typedef struct {
    Document *documents;
    Publication *published;
    Y1Context *runtime;
    char *stdlib;
    bool initialized, shutdown;
} Server;

typedef struct {
    Server *server;
    Publication *results;
} CheckBatch;

static void send_message(const Buffer *body) {
    printf("Content-Length: %zu\r\n\r\n", body->size);
    fwrite(body->data, 1, body->size, stdout);
    fflush(stdout);
}

static void reply(const Json *message, size_t id, const char *result,
                  int error, const char *error_text) {
    Buffer body = {0};
    buffer_text(&body, "{\"jsonrpc\":\"2.0\",\"id\":");
    if (id == JSON_NONE) buffer_text(&body, "null");
    else {
        JsonToken token = message->tokens[id];
        buffer_add(&body, message->text + token.start, token.end - token.start);
    }
    if (error) {
        buffer_format(&body, ",\"error\":{\"code\":%d,\"message\":", error);
        buffer_quote(&body, error_text);
        buffer_text(&body, "}}");
    } else {
        buffer_text(&body, ",\"result\":");
        buffer_text(&body, result);
        buffer_text(&body, "}");
    }
    send_message(&body);
    free(body.data);
}

/* EOF is clean only between complete messages. */
static int read_message(char **text, size_t *length) {
    char header[1024];
    bool first = true, have_length = false;
    for (unsigned count = 0; count < 32; ++count) {
        if (!fgets(header, sizeof(header), stdin))
            return first && feof(stdin) ? 0 : -1;
        first = false;
        size_t size = strlen(header);
        if (size < 2 || strcmp(header + size - 2, "\r\n")) return -1;
        if (size == 2) {
            if (!have_length) return -1;
            *text = lsp_resize(NULL, *length + 1);
            if (fread(*text, 1, *length, stdin) != *length) {
                free(*text);
                *text = NULL;
                return -1;
            }
            (*text)[*length] = 0;
            return 1;
        }
        char *colon = strchr(header, ':');
        if (!colon) return -1;
        *colon = 0;
        for (char *c = header; *c; ++c) *c = (char)tolower((unsigned char)*c);
        if (strcmp(header, "content-length")) continue;
        char *start = colon + 1, *end;
        while (*start == ' ' || *start == '\t') ++start;
        if (have_length || *start < '0' || *start > '9') return -1;
        errno = 0;
        unsigned long n = strtoul(start, &end, 10);
        while (*end == ' ' || *end == '\t') ++end;
        if (errno || strcmp(end, "\r\n") || n > MAX_MESSAGE) return -1;
        *length = (size_t)n;
        have_length = true;
    }
    return -1;
}

static int hex(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    c = (char)tolower((unsigned char)c);
    return c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
}

static char *document_path(Server *server, const char *uri) {
    if (strncmp(uri, "file://", 7)) return NULL;
    const char *part = uri + 7;
    Buffer raw = {0};
    if (!strncmp(part, "localhost/", 10)) part += 9;
    if (*part != '/') {
#ifdef _WIN32
        if (!strchr(part, '/')) return NULL;
        buffer_text(&raw, "//");
#else
        return NULL;
#endif
    }
    for (; *part; ++part) {
        char c = *part;
        if (c == '?' || c == '#') goto invalid;
        if (c == '%') {
            if (!part[1] || !part[2]) goto invalid;
            int high = hex(part[1]), low = hex(part[2]);
            if (high < 0 || low < 0 || !(high || low)) goto invalid;
            c = (char)(high * 16 + low);
            part += 2;
        }
        buffer_add(&raw, &c, 1);
    }
    if (!raw.size) goto invalid;
    size_t offset = 0;
#ifdef _WIN32
    if (raw.size > 3 && raw.data[0] == '/' && raw.data[2] == ':') offset = 1;
#endif
    Y1String path;
    if (y1_fs_absolute(server->runtime, (Y1String){raw.data + offset, raw.size - offset}, &path) != Y1_OK)
        goto invalid;
    char *result = lsp_copy(path.data, path.size);
    y1_free(server->runtime, (void *)path.data);
    free(raw.data);
    return result;
invalid:
    free(raw.data);
    return NULL;
}

static char *path_uri(const char *path) {
    Buffer uri = {0};
    buffer_text(&uri, "file://");
#ifdef _WIN32
    if (path[0] && path[1] == ':') buffer_text(&uri, "/");
    else if (path[0] == '\\' && path[1] == '\\') path += 2;
#endif
    for (const unsigned char *p = (const unsigned char *)path; *p; ++p) {
        unsigned char c = *p;
#ifdef _WIN32
        if (c == '\\') c = '/';
#endif
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
            (c >= '0' && c <= '9') || strchr("-._~/:", c))
            buffer_add(&uri, (const char *)&c, 1);
        else buffer_format(&uri, "%%%02X", (unsigned)c);
    }
    return uri.data;
}

static Publication *publication(CheckBatch *batch, const char *uri, const Document *document) {
    for (Publication *p = batch->results; p; p = p->next)
        if (!strcmp(p->uri, uri)) return p;
    Publication *p = lsp_resize(NULL, sizeof(*p));
    *p = (Publication){.uri=lsp_copy(uri, strlen(uri)), .next=batch->results};
    if (document) { p->has_version = true; p->version = document->version; }
    batch->results = p;
    return p;
}

static void add_diagnostic(void *data, const YDiagnostic *diagnostic) {
    CheckBatch *batch = data;
    Document *document = batch->server->documents;
    while (document && strcmp(document->path, diagnostic->path)) document = document->next;
    char *generated_uri = document ? NULL : path_uri(diagnostic->path);
    Publication *p = publication(batch, document ? document->uri : generated_uri, document);
    free(generated_uri);

    Buffer item = {0};
    buffer_format(&item, "{\"range\":{\"start\":{\"line\":%d,\"character\":%d},",
                  diagnostic->line, diagnostic->column);
    buffer_format(&item, "\"end\":{\"line\":%d,\"character\":%d}},\"severity\":%d,\"source\":\"y1\",",
                  diagnostic->end_line, diagnostic->end_column, diagnostic->warning ? 2 : 1);
    if (*diagnostic->code) {
        buffer_text(&item, "\"code\":");
        buffer_quote(&item, diagnostic->code);
        buffer_text(&item, ",");
    }
    buffer_text(&item, "\"message\":");
    buffer_quote(&item, diagnostic->message);
    buffer_text(&item, "}");
    for (size_t i = 0; i < p->count; ++i) {
        if (!strcmp(p->items[i], item.data)) { free(item.data); return; }
    }
    p->items = lsp_resize(p->items, (p->count + 1) * sizeof(*p->items));
    p->items[p->count++] = item.data;
}

static void publish(const Publication *p) {
    Buffer body = {0};
    buffer_text(&body, "{\"jsonrpc\":\"2.0\",\"method\":\"textDocument/publishDiagnostics\",\"params\":{\"uri\":");
    buffer_quote(&body, p->uri);
    if (p->has_version) buffer_format(&body, ",\"version\":%d", p->version);
    buffer_text(&body, ",\"diagnostics\":[");
    for (size_t i = 0; i < p->count; ++i) {
        if (i) buffer_text(&body, ",");
        buffer_text(&body, p->items[i]);
    }
    buffer_text(&body, "]}}");
    send_message(&body);
    free(body.data);
}

static void clear_items(Publication *p) {
    for (size_t i = 0; i < p->count; ++i) free(p->items[i]);
    free(p->items);
    p->items = NULL;
    p->count = 0;
}

static void free_publications(Publication *p) {
    while (p) {
        Publication *next = p->next;
        clear_items(p);
        free(p->uri);
        free(p);
        p = next;
    }
}

static void check_documents(Server *server) {
    size_t count = 0;
    for (Document *d = server->documents; d; d = d->next) ++count;
    YSourceDocument *sources = count ? lsp_resize(NULL, count * sizeof(*sources)) : NULL;
    CheckBatch batch = {.server=server};
    size_t index = 0;
    for (Document *d = server->documents; d; d = d->next) {
        sources[index++] = (YSourceDocument){d->path, {d->text, d->length}};
        publication(&batch, d->uri, d);
    }
    for (Document *d = server->documents; d; d = d->next) {
        if (y_analyze(d->path, server->stdlib, sources, count, add_diagnostic, &batch) < 0) {
            fputs("y1-lsp: unable to allocate analysis context\n", stderr);
            free_publications(batch.results);
            free(sources);
            return;
        }
    }
    free(sources);
    for (Publication *old = server->published; old; old = old->next) {
        Publication *current = batch.results;
        while (current && strcmp(current->uri, old->uri)) current = current->next;
        if (!current) publish(old); /* Stored publications retain only the URI. */
    }
    free_publications(server->published);
    server->published = batch.results;
    for (Publication *p = server->published; p; p = p->next) {
        publish(p);
        clear_items(p);
        p->has_version = false;
    }
}

static void free_document(Document *document) {
    free(document->uri);
    free(document->path);
    free(document->text);
    free(document);
}

static void update_document(Server *server, const Json *message, const char *method, size_t params) {
    size_t descriptor = json_member(message, params, "textDocument");
    char *uri = json_string(message, json_member(message, descriptor, "uri"), NULL);
    if (!uri) return;
    Document **link = &server->documents;
    while (*link && strcmp((*link)->uri, uri)) link = &(*link)->next;
    Document *current = *link;
    if (!strcmp(method, "textDocument/didClose")) {
        if (current) { *link = current->next; free_document(current); check_documents(server); }
        free(uri);
        return;
    }
    bool open = !strcmp(method, "textDocument/didOpen");
    int version;
    if (!json_integer(message, json_member(message, descriptor, "version"), &version) ||
        (!open && (!current || version <= current->version))) {
        free(uri);
        return;
    }
    size_t text_token = json_member(message, descriptor, "text");
    if (!open) {
        size_t changes = json_member(message, params, "contentChanges");
        if (changes != JSON_NONE && message->tokens[changes].kind == '[' &&
            changes + 1 < message->tokens[changes].next &&
            message->tokens[changes + 1].next == message->tokens[changes].next &&
            json_member(message, changes + 1, "range") == JSON_NONE)
            text_token = json_member(message, changes + 1, "text");
    }
    size_t length;
    char *source = json_string(message, text_token, &length);
    if (!source) { free(uri); return; }
    if (!current) {
        char *path = document_path(server, uri);
        size_t n = path ? strlen(path) : 0;
        if (n < 3 || (strcmp(path + n - 3, ".y0") && strcmp(path + n - 3, ".y1"))) {
            free(path);
            free(source);
            free(uri);
            return;
        }
        current = lsp_resize(NULL, sizeof(*current));
        *current = (Document){.uri=uri, .path=path};
        *link = current;
    } else free(uri);
    free(current->text);
    current->text = source;
    current->length = length;
    current->version = version;
    check_documents(server);
}

static bool dispatch(Server *server, const Json *message) {
    char *version = json_string(message, json_member(message, 0, "jsonrpc"), NULL);
    bool valid = version && !strcmp(version, "2.0");
    free(version);
    if (!valid) {
        reply(message, JSON_NONE, NULL, -32600, "Invalid JSON-RPC message");
        return true;
    }
    size_t method_token = json_member(message, 0, "method");
    size_t id = json_member(message, 0, "id");
    if (id != JSON_NONE) {
        char kind = message->tokens[id].kind;
        int numeric_id;
        if (kind != '"' && !json_integer(message, id, &numeric_id)) {
            reply(message, JSON_NONE, NULL, -32600, "Invalid request id");
            return true;
        }
    }
    char *method = json_string(message, method_token, NULL);
    if (!method) {
        reply(message, id, NULL, -32600, "Invalid request");
        return true;
    }
    bool running = strcmp(method, "exit") != 0;
    if (!strcmp(method, "initialize") && id != JSON_NONE && !server->initialized) {
        server->initialized = true;
        reply(message, id, "{\"capabilities\":{\"positionEncoding\":\"utf-16\","
                           "\"textDocumentSync\":{\"openClose\":true,\"change\":1}},"
                           "\"serverInfo\":{\"name\":\"y1-lsp\"}}", 0, NULL);
    } else if (running && !server->initialized && id != JSON_NONE) {
        reply(message, id, NULL, -32002, "Server not initialized");
    } else if (!strcmp(method, "shutdown") && id != JSON_NONE && !server->shutdown) {
        server->shutdown = true;
        reply(message, id, "null", 0, NULL);
    } else if (running && server->shutdown && id != JSON_NONE) {
        reply(message, id, NULL, -32600, "Server has shut down");
    } else if (running && id != JSON_NONE) {
        reply(message, id, NULL, -32601, "Method not found");
    } else if (server->initialized && !server->shutdown &&
               (!strcmp(method, "textDocument/didOpen") ||
                !strcmp(method, "textDocument/didChange") || !strcmp(method, "textDocument/didClose"))) {
        update_document(server, message, method, json_member(message, 0, "params"));
    }
    free(method);
    return running;
}

static char *stdlib_path(const char *program) {
    Y *y = calloc(1, sizeof(*y));
    if (!y) return NULL;
    if (setjmp(y->failure)) {
        fprintf(stderr, "y1-lsp: %s\n", y->error);
        y_destroy(y);
        free(y);
        return NULL;
    }
    char *path = y_executable_file(y, program);
    char *slash = strrchr(path, '/');
#ifdef _WIN32
    char *backslash = strrchr(path, '\\');
    if (backslash && (!slash || backslash > slash)) slash = backslash;
#endif
    if (!slash) y_fail(y, (YLoc){0}, "cannot locate the standard library directory");
    Buffer directory = {0};
    buffer_add(&directory, path, (size_t)(slash - path));
    buffer_text(&directory, "/lib");
    y_destroy(y);
    free(y);
    return directory.data;
}

int main(int argc, char **argv) {
    if (argc > 2 || (argc == 2 && strcmp(argv[1], "--stdio"))) {
        fputs("usage: y1-lsp [--stdio]\n", stderr);
        return 1;
    }
    y_binary_stdio();
    Server server = {.stdlib=stdlib_path(argv[0]), .runtime=y1_context_create(NULL)};
    int status = 1;
    if (server.stdlib && server.runtime) {
        for (;;) {
            char *text = NULL;
            size_t length = 0;
            int received = read_message(&text, &length);
            if (received <= 0) {
                if (received < 0) fputs("y1-lsp: malformed or truncated message frame\n", stderr);
                status = received == 0 && server.shutdown ? 0 : 1;
                break;
            }
            Json message;
            bool running = true;
            if (json_parse(&message, text, length)) running = dispatch(&server, &message);
            else reply(&message, JSON_NONE, NULL, -32700, "Parse error");
            free(message.tokens);
            free(text);
            if (!running) { status = server.shutdown ? 0 : 1; break; }
        }
    }
    while (server.documents) {
        Document *next = server.documents->next;
        free_document(server.documents);
        server.documents = next;
    }
    free_publications(server.published);
    free(server.stdlib);
    if (server.runtime) y1_context_destroy(server.runtime);
    return status;
}
