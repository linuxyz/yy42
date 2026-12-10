#ifndef YY42_PLATFORM_H
#define YY42_PLATFORM_H
#include "yy42.h"
#include <string.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <wchar.h>
typedef int YSocketLength;
static inline wchar_t *y_wide(Y *y, YText text) {
    if (memchr(text.data, 0, text.size))
        y_fail(y, (YLoc){0}, "OS text contains NUL");
    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data, (int)text.size, NULL, 0);
    if (!n && text.size)
        y_fail(y, (YLoc){0}, "invalid OS text");
    wchar_t *out = y_alloc(y, ((size_t)n + 1) * sizeof(*out));
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data, (int)text.size, out, n);
    return out;
}
static inline YText y_narrow(Y *y, const wchar_t *text) {
    size_t size = wcslen(text);
    int n =
        WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text, (int)size, NULL, 0, NULL, NULL);
    if (!n && size)
        y_fail(y, (YLoc){0}, "invalid OS Unicode");
    char *out = y_alloc(y, (size_t)n + 1);
    WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text, (int)size, out, n, NULL, NULL);
    return (YText){out, (size_t)n};
}
#else
#include <unistd.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
typedef int SOCKET;
typedef socklen_t YSocketLength;
#define INVALID_SOCKET (-1)
#define SOCKET_ERROR (-1)
#define closesocket close
#endif
const char *y_os_text(Y *, YText);
FILE *y_open_file(Y *, YText, const char *);
char *y_absolute_file(Y *, const char *);
char *y_executable_file(Y *, const char *);
void y_binary_stdio(void);
int y_is_terminal(int);
void y_make_directory(Y *, const char *);
YFileIdentity y_file_identity(Y *, const char *);
bool y_equal_file_identity(YFileIdentity, YFileIdentity);
bool y_same_file(Y *,const char *,const char *);
#endif
