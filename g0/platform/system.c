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
    DWORD length=GetFullPathNameW(y_wide(y, (YText){(char *)path, strlen(path)}), 32768, wide, NULL);
    if (!length || length>=32768)
        y_fail(y, (YLoc){path, 1, 1}, "cannot resolve path");
    HANDLE file=CreateFileW(wide,0,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,NULL,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS,NULL);
    if(file!=INVALID_HANDLE_VALUE){wchar_t final[32768];DWORD n=GetFinalPathNameByHandleW(file,final,32768,FILE_NAME_NORMALIZED|VOLUME_NAME_DOS);CloseHandle(file);
        if(n&&n<32768){
            if(!wcsncmp(final,L"\\\\?\\UNC\\",8)){wchar_t*unc=y_alloc(y,((size_t)n+1)*sizeof(*unc));unc[0]='\\';unc[1]='\\';wcscpy(unc+2,final+8);return y_narrow(y,unc).data;}
            return y_narrow(y,!wcsncmp(final,L"\\\\?\\",4)?final+4:final).data;
        }}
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
YFileIdentity y_file_identity(Y *y, const char *path) {
#ifdef _WIN32
    HANDLE file = CreateFileW(y_wide(y, (YText){(char *)path, strlen(path)}), FILE_READ_ATTRIBUTES,
                              FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING,
                              FILE_FLAG_BACKUP_SEMANTICS, NULL);
    if (file == INVALID_HANDLE_VALUE)
        return (YFileIdentity){0};
    BY_HANDLE_FILE_INFORMATION info;
    bool valid = GetFileInformationByHandle(file, &info);
    CloseHandle(file);
    if (!valid)
        return (YFileIdentity){0};
    return (YFileIdentity){info.dwVolumeSerialNumber, (uint64_t)info.nFileIndexHigh << 32 | info.nFileIndexLow, true};
#else
    (void)y;
    struct stat info;
    if (stat(path, &info))
        return (YFileIdentity){0};
    return (YFileIdentity){(uint64_t)info.st_dev, (uint64_t)info.st_ino, true};
#endif
}

bool y_equal_file_identity(YFileIdentity a, YFileIdentity b) {
    return a.valid && b.valid && a.device == b.device && a.file == b.file;
}

bool y_same_file(Y *y, const char *a, const char *b) {
    YFileIdentity first = y_file_identity(y, a);
    return first.valid && y_equal_file_identity(first, y_file_identity(y, b));
}
