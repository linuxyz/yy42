#include "yy42.h"
#include <string.h>
#include <ctype.h>
#include "platform.h"
#ifndef _WIN32
#include <iconv.h>
#include <langinfo.h>
#include <errno.h>
#endif

/* File decoding happens before lexing; REPL input already arrives as UTF-8. */
YText y_source(Y *y, YText bytes, const char *file) {
    YLoc loc = {file, 1, 1};
    size_t length = strlen(file);
    bool y0 = length >= 3 && !strcmp(file + length - 3, ".y0");
    bool bom = bytes.size >= 3 && !memcmp(bytes.data, "\xef\xbb\xbf", 3);
    bool utf16 = bytes.size >= 2 &&
                 (((unsigned char)bytes.data[0] == 255 && (unsigned char)bytes.data[1] == 254) ||
                  ((unsigned char)bytes.data[0] == 254 && (unsigned char)bytes.data[1] == 255));
    if (utf16) {
        if (y0)
            y_fail(y, loc, "Y0 source requires UTF-8");
        return bytes;
    }
    size_t start = bom ? 3 : 0;
    char codec[64] = {0};
    bool second = true;
    for (int row = 0; row < 2 && start < bytes.size && second; ++row) {
        size_t end = start;
        while (end < bytes.size && bytes.data[end] != '\n' && bytes.data[end] != '\r')
            ++end;
        size_t first = start;
        while (first < end && (bytes.data[first] == ' ' || bytes.data[first] == '\t'))
            ++first;
        bool comment =
            first + 1 < end && ((bytes.data[first] == '/' &&
                                 (bytes.data[first + 1] == '/' || bytes.data[first + 1] == '*')) ||
                                (bytes.data[first] == '#' && bytes.data[first + 1] == '!'));
        bool hash = first < end && bytes.data[first] == '#';
        second = first == end || comment;
        if (comment || hash) {
            for (size_t at = first; at + 6 <= end; ++at) {
                if (memcmp(bytes.data + at, "coding", 6))
                    continue;
                size_t p = at + 6;
                if (p == end || (bytes.data[p] != ':' && bytes.data[p] != '='))
                    continue;
                ++p;
                while (p < end && (bytes.data[p] == ' ' || bytes.data[p] == '\t'))
                    ++p;
                size_t n = 0;
                while (p < end && (isalnum((unsigned char)bytes.data[p]) || bytes.data[p] == '-' ||
                                   bytes.data[p] == '_')) {
                    if (n + 1 >= sizeof(codec))
                        y_fail(y, loc, "source encoding name too long");
                    codec[n++] = (char)tolower((unsigned char)bytes.data[p++]);
                }
                codec[n] = 0;
                if (!n)
                    y_fail(y, loc, "missing source encoding");
                break;
            }
        }
        if (*codec)
            break;
        start = end;
        if (start < bytes.size && bytes.data[start] == '\r')
            ++start;
        if (start < bytes.size && bytes.data[start] == '\n')
            ++start;
    }
    bool utf8 = !strcmp(codec, "utf-8") || !strcmp(codec, "utf8");
    if (bom && *codec && !utf8)
        y_fail(y, loc, "UTF-8 BOM conflicts with coding declaration");
    if (y0 && *codec && !utf8)
        y_fail(y, loc, "Y0 source requires UTF-8");
    if (bom || utf8 || y0)
        return bytes;
    if (!strcmp(codec, "latin-1") || !strcmp(codec, "latin1") || !strcmp(codec, "iso-8859-1")) {
        uint32_t *scalars = y_alloc(y, bytes.size * sizeof(*scalars));
        for (size_t i = 0; i < bytes.size; ++i)
            scalars[i] = (unsigned char)bytes.data[i];
        return y_utf8(y, scalars, bytes.size);
    }
#ifdef _WIN32
    UINT page = CP_ACP;
    if (!*codec) {
    } else if (!strcmp(codec, "gbk") || !strcmp(codec, "cp936"))
        page = 936;
    else if (!strcmp(codec, "gb18030"))
        page = 54936;
    else if (!strcmp(codec, "big5") || !strcmp(codec, "cp950"))
        page = 950;
    else if (!strcmp(codec, "cp1252") || !strcmp(codec, "windows-1252"))
        page = 1252;
    else if (!strcmp(codec, "ascii") || !strcmp(codec, "us-ascii"))
        page = 20127;
    else
        y_fail(y, loc, "unknown source encoding: %s", codec);
    if (!bytes.size)
        return bytes;
    if (bytes.size > INT32_MAX)
        y_fail(y, loc, "source too large");
    if (page == 20127)
        for (size_t i = 0; i < bytes.size; ++i)
            if ((unsigned char)bytes.data[i] > 127)
                y_fail(y, loc, "invalid ASCII source");
    int n = MultiByteToWideChar(page, MB_ERR_INVALID_CHARS, bytes.data, (int)bytes.size, NULL, 0);
    if (!n)
        y_fail(y, loc, "invalid source encoding");
    wchar_t *wide = y_alloc(y, (size_t)n * sizeof(*wide));
    MultiByteToWideChar(page, MB_ERR_INVALID_CHARS, bytes.data, (int)bytes.size, wide, n);
    int count = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide, n, NULL, 0, NULL, NULL);
    if (!count)
        y_fail(y, loc, "invalid source Unicode");
    char *out = y_alloc(y, (size_t)count + 1);
    WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide, n, out, count, NULL, NULL);
    return (YText){out, (size_t)count};
#else
    const char *encoding = *codec ? codec : nl_langinfo(CODESET);
    iconv_t conversion = iconv_open("UTF-8", encoding);
    if (conversion == (iconv_t)-1)
        y_fail(y, loc, "unknown source encoding: %s", encoding);
    if (bytes.size > (SIZE_MAX - 16) / 4) {
        iconv_close(conversion);
        y_fail(y, loc, "source too large");
    }
    size_t capacity = bytes.size * 4 + 16, remaining = bytes.size, available = capacity;
    char *out = y_alloc(y, capacity + 1), *destination = out, *source = bytes.data;
    size_t status = iconv(conversion, &source, &remaining, &destination, &available);
    if (status == (size_t)-1 || remaining ||
        iconv(conversion, NULL, NULL, &destination, &available) == (size_t)-1) {
        iconv_close(conversion);
        y_fail(y, loc, "invalid source encoding");
    }
    iconv_close(conversion);
    return (YText){out, (size_t)(destination - out)};
#endif
}
