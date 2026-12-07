#include "runtime/process.hpp"
#include "y1.hpp"
#include <cerrno>
#include <exception>
#include <thread>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>
extern char **environ;
#endif

namespace y1 {
static void no_nul(const std::string &value) {
    if (value.find('\0') != std::string::npos)
        throw std::runtime_error("process argument or directory contains NUL");
}
static void join(std::vector<std::thread> &threads) {
    for (auto &thread : threads)
        if (thread.joinable())
            thread.join();
}

#ifdef _WIN32
struct Handle {
    HANDLE value = nullptr;
    ~Handle() {
        reset();
    }
    void reset() {
        if (value && value != INVALID_HANDLE_VALUE)
            CloseHandle(value);
        value = nullptr;
    }
};
static std::wstring wide(const std::string &value) {
    auto text = utf16(decode_utf8(value));
    return std::wstring(text.begin(), text.end());
}
static std::wstring quote(const std::string &value) {
    auto text = wide(value);
    std::wstring result = L"\"";
    size_t slashes = 0;
    for (wchar_t c : text) {
        if (c == L'\\') {
            ++slashes;
            continue;
        }
        result.append(c == L'"' ? slashes * 2 + 1 : slashes, L'\\');
        result += c;
        slashes = 0;
    }
    result.append(slashes * 2, L'\\');
    return result + L'"';
}
static void win_error(const char *operation) {
    DWORD code = GetLastError();
    throw std::runtime_error(std::string(operation) + " failed (Windows error " +
                             std::to_string(code) + ")");
}
struct Attributes {
    std::vector<unsigned char> buffer;
    LPPROC_THREAD_ATTRIBUTE_LIST value = nullptr;
    ~Attributes() {
        if (value)
            DeleteProcThreadAttributeList(value);
    }
};

ProcessOutput run_process(const std::vector<std::string> &argv, const std::string &input,
                          const std::string &directory) {
    if (argv.empty() || argv[0].empty())
        throw std::runtime_error("process.run requires a nonempty executable argument");
    for (auto &arg : argv)
        no_nul(arg);
    no_nul(directory);
    std::wstring command;
    for (auto &arg : argv) {
        if (!command.empty())
            command += L' ';
        command += quote(arg);
    }
    if (command.size() >= 32767)
        throw std::runtime_error("process command line exceeds Windows limit");
    auto cwd = wide(directory);
    SECURITY_ATTRIBUTES security{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
    Handle in_read, in_write, out_read, out_write, err_read, err_write;
    if (!CreatePipe(&in_read.value, &in_write.value, &security, 0) ||
        !CreatePipe(&out_read.value, &out_write.value, &security, 0) ||
        !CreatePipe(&err_read.value, &err_write.value, &security, 0))
        win_error("CreatePipe");
    for (HANDLE handle : {in_write.value, out_read.value, err_read.value})
        if (!SetHandleInformation(handle, HANDLE_FLAG_INHERIT, 0))
            win_error("SetHandleInformation");
    SIZE_T bytes = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &bytes);
    Attributes attributes;
    attributes.buffer.resize(bytes);
    auto list = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attributes.buffer.data());
    if (!InitializeProcThreadAttributeList(list, 1, 0, &bytes))
        win_error("InitializeProcThreadAttributeList");
    attributes.value = list;
    HANDLE inherited[]{in_read.value, out_write.value, err_write.value};
    if (!UpdateProcThreadAttribute(list, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, inherited,
                                   sizeof(inherited), nullptr, nullptr))
        win_error("UpdateProcThreadAttribute");
    STARTUPINFOEXW startup{};
    startup.StartupInfo.cb = sizeof(startup);
    startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    startup.StartupInfo.hStdInput = in_read.value;
    startup.StartupInfo.hStdOutput = out_write.value;
    startup.StartupInfo.hStdError = err_write.value;
    startup.lpAttributeList = list;
    PROCESS_INFORMATION child{};
    if (!CreateProcessW(nullptr, command.data(), nullptr, nullptr, TRUE,
                        EXTENDED_STARTUPINFO_PRESENT | CREATE_NO_WINDOW, nullptr,
                        directory.empty() ? nullptr : cwd.c_str(), &startup.StartupInfo, &child))
        win_error("process startup");
    Handle process, primary_thread;
    process.value = child.hProcess;
    primary_thread.value = child.hThread;
    in_read.reset();
    out_write.reset();
    err_write.reset();
    primary_thread.reset();
    ProcessOutput result;
    DWORD out_error = 0, err_error = 0, write_error = 0;
    std::exception_ptr out_allocation, err_allocation;
    auto read = [&](HANDLE pipe, std::string &text, DWORD &error, std::exception_ptr &allocation) {
        char block[16384];
        DWORD count = 0;
        while (true) {
            if (!ReadFile(pipe, block, sizeof(block), &count, nullptr)) {
                DWORD code = GetLastError();
                if (code != ERROR_BROKEN_PIPE)
                    error = code;
                break;
            }
            if (!count)
                break;
            if (!allocation)
                try {
                    text.append(block, count);
                } catch (...) {
                    allocation = std::current_exception();
                }
        }
    };
    std::vector<std::thread> workers;
    try {
        workers.emplace_back(
            [&] { read(out_read.value, result.output, out_error, out_allocation); });
        workers.emplace_back(
            [&] { read(err_read.value, result.error, err_error, err_allocation); });
        workers.emplace_back([&] {
            size_t offset = 0;
            while (offset < input.size()) {
                DWORD count = 0, requested = DWORD(std::min<size_t>(input.size() - offset, 65536));
                if (!WriteFile(in_write.value, input.data() + offset, requested, &count, nullptr)) {
                    DWORD code = GetLastError();
                    if (code != ERROR_BROKEN_PIPE && code != ERROR_NO_DATA)
                        write_error = code;
                    break;
                }
                if (!count) {
                    write_error = ERROR_WRITE_FAULT;
                    break;
                }
                offset += count;
            }
            in_write.reset();
        });
    } catch (...) {
        TerminateProcess(process.value, 1);
        WaitForSingleObject(process.value, INFINITE);
        join(workers);
        throw;
    }
    DWORD waited = WaitForSingleObject(process.value, INFINITE), status = 0;
    if (waited != WAIT_OBJECT_0) {
        TerminateProcess(process.value, 1);
        WaitForSingleObject(process.value, INFINITE);
        join(workers);
        win_error("WaitForSingleObject");
    }
    bool status_ok = GetExitCodeProcess(process.value, &status) != 0;
    join(workers);
    if (!status_ok)
        win_error("GetExitCodeProcess");
    if (out_allocation)
        std::rethrow_exception(out_allocation);
    if (err_allocation)
        std::rethrow_exception(err_allocation);
    if (out_error || err_error || write_error)
        throw std::runtime_error("process pipe I/O failed");
    result.status = int32_t(status);
    return result;
}
#else
struct Descriptor {
    int value = -1;
    ~Descriptor() {
        reset();
    }
    void reset() {
        if (value >= 0)
            ::close(value);
        value = -1;
    }
};
static void make_pipe(Descriptor &read, Descriptor &write) {
    int descriptors[2];
    if (::pipe(descriptors))
        throw std::runtime_error("process pipe failed");
    read.value = descriptors[0];
    write.value = descriptors[1];
    if (fcntl(read.value, F_SETFD, FD_CLOEXEC) || fcntl(write.value, F_SETFD, FD_CLOEXEC))
        throw std::runtime_error("process pipe flags failed");
}
ProcessOutput run_process(const std::vector<std::string> &argv, const std::string &input,
                          const std::string &directory) {
    if (argv.empty() || argv[0].empty())
        throw std::runtime_error("process.run requires a nonempty executable argument");
    for (auto &arg : argv)
        no_nul(arg);
    no_nul(directory);
    std::vector<char *> arguments;
    for (auto &arg : argv)
        arguments.push_back(const_cast<char *>(arg.c_str()));
    arguments.push_back(nullptr);
    std::vector<std::string> paths;
    if (argv[0].find('/') != std::string::npos)
        paths.push_back(argv[0]);
    else {
        const char *environment = std::getenv("PATH");
        std::stringstream path(environment ? environment : "/bin:/usr/bin");
        std::string part;
        while (std::getline(path, part, ':'))
            paths.push_back((part.empty() ? "." : part) + "/" + argv[0]);
    }
    Descriptor in_read, in_write, out_read, out_write, err_read, err_write, start_read, start_write;
    make_pipe(in_read, in_write);
    make_pipe(out_read, out_write);
    make_pipe(err_read, err_write);
    make_pipe(start_read, start_write);
    pid_t pid = fork();
    if (pid < 0)
        throw std::runtime_error("process fork failed");
    if (pid == 0) {
        auto fail_start = [&](int code) {
            ::write(start_write.value, &code, sizeof(code));
            _exit(127);
        };
        if (dup2(in_read.value, 0) < 0 || dup2(out_write.value, 1) < 0 ||
            dup2(err_write.value, 2) < 0)
            fail_start(errno);
        for (int fd : {in_read.value, in_write.value, out_read.value, out_write.value,
                       err_read.value, err_write.value, start_read.value})
            if (fd > 2)
                ::close(fd);
        if (!directory.empty() && chdir(directory.c_str()))
            fail_start(errno);
        int last = ENOENT;
        for (auto &path : paths) {
            execve(path.c_str(), arguments.data(), environ);
            last = errno;
            if (last != ENOENT && last != ENOTDIR && last != EACCES)
                break;
        }
        fail_start(last);
    }
    in_read.reset();
    out_write.reset();
    err_write.reset();
    start_write.reset();
    int start_error = 0;
    ssize_t received;
    do {
        received = ::read(start_read.value, &start_error, sizeof(start_error));
    } while (received < 0 && errno == EINTR);
    start_read.reset();
    if (received != 0) {
        int status;
        while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {
        }
        throw std::runtime_error("process startup failed (errno " + std::to_string(start_error) +
                                 ")");
    }
    ProcessOutput result;
    int out_error = 0, err_error = 0, write_error = 0;
    std::exception_ptr out_allocation, err_allocation;
    auto read = [&](int fd, std::string &text, int &error, std::exception_ptr &allocation) {
        char block[16384];
        for (;;) {
            ssize_t count = ::read(fd, block, sizeof(block));
            if (count < 0 && errno == EINTR)
                continue;
            if (count < 0) {
                error = errno;
                break;
            }
            if (count == 0)
                break;
            if (!allocation)
                try {
                    text.append(block, size_t(count));
                } catch (...) {
                    allocation = std::current_exception();
                }
        }
    };
    std::vector<std::thread> workers;
    try {
        workers.emplace_back(
            [&] { read(out_read.value, result.output, out_error, out_allocation); });
        workers.emplace_back(
            [&] { read(err_read.value, result.error, err_error, err_allocation); });
        workers.emplace_back([&] {
            sigset_t signals;
            sigemptyset(&signals);
            sigaddset(&signals, SIGPIPE);
            pthread_sigmask(SIG_BLOCK, &signals, nullptr);
            size_t offset = 0;
            while (offset < input.size()) {
                ssize_t count =
                    ::write(in_write.value, input.data() + offset, input.size() - offset);
                if (count < 0 && errno == EINTR)
                    continue;
                if (count <= 0) {
                    if (errno != EPIPE)
                        write_error = errno;
                    break;
                }
                offset += size_t(count);
            }
            in_write.reset();
        });
    } catch (...) {
        kill(pid, SIGKILL);
        int status;
        while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {
        }
        join(workers);
        throw;
    }
    int status = 0;
    pid_t waited;
    do {
        waited = waitpid(pid, &status, 0);
    } while (waited < 0 && errno == EINTR);
    if (waited < 0)
        kill(pid, SIGKILL);
    join(workers);
    if (waited < 0)
        throw std::runtime_error("process wait failed");
    if (out_allocation)
        std::rethrow_exception(out_allocation);
    if (err_allocation)
        std::rethrow_exception(err_allocation);
    if (out_error || err_error || write_error)
        throw std::runtime_error("process pipe I/O failed");
    result.status = WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
    return result;
}
#endif
} // namespace y1
