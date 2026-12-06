#include "internal.h"
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdlib.h>
#include <string.h>
typedef struct {
    HANDLE handle;
    char *data;
    size_t size, capacity;
    bool write, failed;
} PipeTask;
static DWORD WINAPI pipe_thread(void *raw) {
    PipeTask *p = raw;
    if (p->write) {
        size_t at = 0;
        while (at < p->size) {
            DWORD n = 0, amount = (DWORD)(p->size - at > 65536 ? 65536 : p->size - at);
            if (!WriteFile(p->handle, p->data + at, amount, &n, NULL)) {
                if (GetLastError() != ERROR_BROKEN_PIPE && GetLastError() != ERROR_NO_DATA)
                    p->failed = true;
                break;
            }
            at += n;
        }
    } else {
        char block[8192];
        DWORD n; BOOL read_ok;
        while ((read_ok=ReadFile(p->handle, block, sizeof(block), &n, NULL)) && n) {
            if ((size_t)n > SIZE_MAX-p->size) {p->failed=true;break;}
            if (p->size + n > p->capacity) {
                size_t cap = p->capacity ? p->capacity * 2 : 16384;
                while (cap < p->size + n) {if(cap>SIZE_MAX/2) {p->failed=true;break;} cap*=2;}
                if(p->failed) break;
                char *data = realloc(p->data, cap);
                if (!data) {
                    p->failed = true;
                    break;
                }
                p->data = data;
                p->capacity = cap;
            }
            memcpy(p->data + p->size, block, n);
            p->size += n;
        }
        if(!read_ok&&GetLastError()!=ERROR_BROKEN_PIPE) p->failed=true;
    }
    CloseHandle(p->handle);
    return 0;
}
static size_t quote(wchar_t *out, const wchar_t *s) {
    size_t n = 0;
    out[n++] = L'"';
    size_t slashes = 0;
    for (; *s; ++s) {
        if (*s == L'\\') {
            ++slashes;
            continue;
        }
        if (*s == L'"') {
            for (size_t i = 0; i < slashes * 2 + 1; ++i)
                out[n++] = L'\\';
            out[n++] = L'"';
            slashes = 0;
            continue;
        }
        for (size_t i = 0; i < slashes; ++i)
            out[n++] = L'\\';
        slashes = 0;
        out[n++] = *s;
    }
    for (size_t i = 0; i < slashes * 2; ++i)
        out[n++] = L'\\';
    out[n++] = L'"';
    return n;
}
Y1Status y1_process_run_bytes(Y1Context *y,Y1Strings args,Y1Bytes bytes,Y1String cwd,Y1ProcessResult *out) {
    if(!args.size||!args.data[0].size) return y1_rt_error(y,Y1_ERROR_ARGUMENT,"process requires a nonempty executable argv");
    Y1String input={(const char *)bytes.data,bytes.size};
    wchar_t *command=y1_alloc(y,32768*sizeof(*command)); if(!command) return Y1_ERROR_MEMORY;
    size_t length=0;
    for(size_t i=0;i<args.size;++i) {
        Y1String arg=args.data[i];
        if(arg.size>16000||length+arg.size*2+4>=32768) return y1_rt_error(y,Y1_ERROR_RANGE,"process command line too long");
        wchar_t *wide; Y1Status result=y1_rt_wide(y,arg,&wide); if(result) return result;
        if(i) command[length++]=L' '; length+=quote(command+length,wide); y1_free(y,wide);
    }
    command[length]=0;
    wchar_t *directory=NULL;
    if(cwd.size) {Y1Status result=y1_rt_wide(y,cwd,&directory); if(result) return result;}
    SECURITY_ATTRIBUTES attributes = {sizeof(attributes), NULL, TRUE};
    HANDLE child_in = NULL, parent_in = NULL, child_out = NULL, parent_out = NULL, child_err = NULL,
           parent_err = NULL;
    if (!CreatePipe(&child_in, &parent_in, &attributes, 0) ||
        !CreatePipe(&parent_out, &child_out, &attributes, 0) ||
        !CreatePipe(&parent_err, &child_err, &attributes, 0)) {
        HANDLE all[] = {child_in, parent_in, child_out, parent_out, child_err, parent_err};
        for (size_t i = 0; i < 6; ++i)
            if (all[i])
                CloseHandle(all[i]);
        return y1_rt_error(y,Y1_ERROR_IO,"cannot create process pipes");
    }
    SetHandleInformation(parent_in, HANDLE_FLAG_INHERIT, 0);
    SetHandleInformation(parent_out, HANDLE_FLAG_INHERIT, 0);
    SetHandleInformation(parent_err, HANDLE_FLAG_INHERIT, 0);
    STARTUPINFOW startup;
    PROCESS_INFORMATION process;
    memset(&startup, 0, sizeof(startup));
    memset(&process, 0, sizeof(process));
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdInput = child_in;
    startup.hStdOutput = child_out;
    startup.hStdError = child_err;
    BOOL ok = CreateProcessW(NULL, command, NULL, NULL, TRUE, CREATE_NO_WINDOW, NULL, directory,
                             &startup, &process);
    CloseHandle(child_in);
    CloseHandle(child_out);
    CloseHandle(child_err);
    if (!ok) {
        CloseHandle(parent_in);
        CloseHandle(parent_out);
        CloseHandle(parent_err);
        return y1_rt_error(y,Y1_ERROR_IO,"process startup failed");
    }
    PipeTask pipes[3] = {{parent_in, (char *)input.data, input.size, 0, true, false},
                         {parent_out, NULL, 0, 0, false, false},
                         {parent_err, NULL, 0, 0, false, false}};
    HANDLE threads[3] = {NULL, NULL, NULL};
    bool failed = false;
    for (size_t i = 0; i < 3; ++i) {
        threads[i] = CreateThread(NULL, 0, pipe_thread, pipes + i, 0, NULL);
        if (!threads[i]) {
            failed = true;
            break;
        }
    }
    if (failed)
        TerminateProcess(process.hProcess, 1);
    WaitForSingleObject(process.hProcess, INFINITE);
    for (size_t i = 0; i < 3; ++i)
        if (threads[i]) {
            WaitForSingleObject(threads[i], INFINITE);
            CloseHandle(threads[i]);
        } else
            CloseHandle(pipes[i].handle);
    DWORD status = 1;
    GetExitCodeProcess(process.hProcess, &status);
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    char *output = y1_rt_string(y, pipes[1].data ? pipes[1].data : "", pipes[1].size),
         *errors = y1_rt_string(y, pipes[2].data ? pipes[2].data : "", pipes[2].size);
    free(pipes[1].data);
    free(pipes[2].data);
    if (!output || !errors) return Y1_ERROR_MEMORY;
    if (failed || pipes[0].failed || pipes[1].failed || pipes[2].failed)
        return y1_rt_error(y,Y1_ERROR_IO,"process pipe failure");
    *out=(Y1ProcessResult){(int32_t)status,{(const unsigned char *)output,pipes[1].size},{(const unsigned char *)errors,pipes[2].size}};
    return Y1_OK;
}
#endif
