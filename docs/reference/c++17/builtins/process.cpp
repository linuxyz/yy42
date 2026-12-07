#include "builtins/registry.hpp"
#include "runtime/process.hpp"
#include <cstdlib>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <io.h>
#else
#include <unistd.h>
#endif
namespace y1 {
static BuiltinResults impl_pid(BuiltinContext &ctx) {

#ifdef _WIN32
    return {ctx.integer(GetCurrentProcessId(), ctx.type("u64"))};
#else
    return {ctx.integer(getpid(), ctx.type("u64"))};
#endif
}

static BuiltinResults impl_run(BuiltinContext &ctx) {
    std::vector<std::string> argv;
    for (auto &item : ctx.args()[0].aggregate->items)
        argv.push_back(utf8(scalars(item->value.text)));
    std::string input;
    bool binary = ctx.args().size() > 1 && ctx.args()[1].type->kind == Kind::Array;
    if (ctx.args().size() > 1) {
        if (binary)
            for (auto &item : ctx.args()[1].aggregate->items)
                input += char(item->value.integer.low());
        else
            input = ctx.text(1);
    }
    auto result = run_process(argv, input, ctx.args().size() > 2 ? ctx.text(2) : "");
    return {ctx.integer(result.status),
            binary ? ctx.bytes(result.output) : ctx.utf8_string(result.output),
            binary ? ctx.bytes(result.error) : ctx.utf8_string(result.error)};
}
static std::tuple<std::string, bool> impl_environment(BuiltinContext &ctx, std::string name) {
    if (name.empty() || name.find('\0') != std::string::npos || name.find('=') != std::string::npos)
        fail(ctx.location(), "invalid environment variable name");
#ifdef _WIN32
    auto u = utf16(decode_utf8(name));
    std::wstring key(u.begin(), u.end());
    SetLastError(ERROR_SUCCESS);
    DWORD size = GetEnvironmentVariableW(key.c_str(), nullptr, 0);
    if (!size) {
        if (GetLastError() == ERROR_ENVVAR_NOT_FOUND)
            return {"", false};
        if (GetLastError() == ERROR_SUCCESS)
            return {"", true};
        fail(ctx.location(), "environment lookup failed");
    }
    for (;;) {
        std::wstring buffer(size, L'\0');
        SetLastError(ERROR_SUCCESS);
        DWORD length = GetEnvironmentVariableW(key.c_str(), buffer.data(), size);
        if (length >= size) {
            size = length;
            continue;
        }
        if (!length && GetLastError() == ERROR_ENVVAR_NOT_FOUND)
            return {"", false};
        if (!length && GetLastError() != ERROR_SUCCESS)
            fail(ctx.location(), "environment lookup failed");
        buffer.resize(length);
        return {utf8(scalars(std::u16string(buffer.begin(), buffer.end()))), true};
    }
#else
    const char *value = std::getenv(name.c_str());
    return {value ? std::string(value) : "", value != nullptr};
#endif
}
static BuiltinResults impl_arguments(BuiltinContext &ctx) {
    auto result = ctx.defaults(ctx.array(ctx.type("str"), {-2}));
    for (const auto &argument : ctx.script_arguments()) {
        auto cell = std::make_shared<Slot>();
        cell->value = ctx.utf8_string(argument);
        result.aggregate->items.push_back(cell);
    }
    result.aggregate->shape = {int64_t(result.aggregate->items.size())};
    return {result};
}
static bool impl_is_terminal(BuiltinContext &ctx, int32_t stream) {
    if (stream < 0 || stream > 2) fail(ctx.location(), "terminal stream must be 0, 1 or 2");
#ifdef _WIN32
    return _isatty(stream) != 0;
#else
    return isatty(stream) != 0;
#endif
}

void register_process(BuiltinRegistry &registry) {
    registry.add("sys/process", "fn args() str[*];", &impl_arguments,
                 Effects::MayFail | Effects::Process | Effects::Allocate);
    registry.scalar("sys/process", "is_terminal", &impl_is_terminal,
                    Effects::MayFail | Effects::Process);
    const auto effects =
        Effects::MayFail | Effects::Process | Effects::InputOutput | Effects::Allocate;
    registry.add("sys/process", "fn run(const str[] argv) (i32, str, str);", &impl_run, effects);
    registry.add("sys/process", "fn run(const str[] argv, const str input) (i32, str, str);",
                 &impl_run, effects);
    registry.add("sys/process",
                 "fn run(const str[] argv, const str input, const str directory) (i32, str, str);",
                 &impl_run, effects);
    registry.add("sys/process",
                 "fn run_bytes(const str[] argv, const u8[] input) (i32, u8[*], u8[*]);",
                 &impl_run, effects);
    registry.add("sys/process",
                 "fn run_bytes(const str[] argv, const u8[] input, const str directory) (i32, "
                 "u8[*], u8[*]);",
                 &impl_run, effects);
    registry.scalar("sys/process", "env", &impl_environment,
                    Effects::MayFail | Effects::Process | Effects::Allocate);

    registry.add("sys/process", "fn pid() u64;", &impl_pid, Effects::MayFail | Effects::Process);
}
} // namespace y1
