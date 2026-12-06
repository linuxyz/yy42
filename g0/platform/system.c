#include "platform.h"
#include <stdlib.h>
#include <errno.h>
#ifdef _WIN32
#include <io.h>
#include <fcntl.h>
#include <direct.h>
#else
#include <sys/stat.h>
#include <signal.h>
#endif

const char *y_os_text(Y *y, YText text) {
    if (memchr(text.data, 0, text.size))
        y_fail(y, (YLoc){0}, "OS text contains NUL");
    return y_string(y, text.data, text.size);
}
FILE *y_open_file(Y *y, YText path, const char *mode) {
#ifdef _WIN32
    return _wfopen(y_wide(y, path), y_wide(y, (YText){(char *)mode, strlen(mode)}));
#else
    return fopen(y_os_text(y, path), mode);
#endif
}
char *y_absolute_file(Y *y, const char *path) {
#ifdef _WIN32
    wchar_t wide[32768];
    if (!GetFullPathNameW(y_wide(y, (YText){(char *)path, strlen(path)}), 32768, wide, NULL))
        y_fail(y, (YLoc){path, 1, 1}, "cannot resolve path");
    return y_narrow(y, wide).data;
#else
    char *absolute = realpath(path, NULL);
    if (!absolute)
        y_fail(y, (YLoc){path, 1, 1}, "cannot resolve path: %s", strerror(errno));
    char *out = y_string(y, absolute, strlen(absolute));
    free(absolute);
    return out;
#endif
}
char *y_executable_file(Y *y, const char *argument) {
#ifdef _WIN32
    (void)argument;
    wchar_t path[32768];
    DWORD n = GetModuleFileNameW(NULL, path, 32768);
    if (!n || n >= 32768)
        y_fail(y, (YLoc){0}, "cannot resolve executable path");
    return y_narrow(y, path).data;
#else
    char path[32768];
    ssize_t n = readlink("/proc/self/exe", path, sizeof(path) - 1);
    if (n >= 0) {
        path[n] = 0;
        return y_string(y, path, (size_t)n);
    }
    return y_absolute_file(y, argument);
#endif
}
void y_binary_stdio(void) {
#ifdef _WIN32
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
    _setmode(_fileno(stderr), _O_BINARY);
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCP(CP_UTF8);
#else
    signal(SIGPIPE, SIG_IGN);
#endif
}
int y_is_terminal(int fd) {
#ifdef _WIN32
    return _isatty(fd);
#else
    return isatty(fd);
#endif
}
void y_make_directory(Y *y, const char *path) {
#ifdef _WIN32
    _wmkdir(y_wide(y, (YText){(char *)path, strlen(path)}));
#else
    (void)y;
    mkdir(path, 0755);
#endif
}
