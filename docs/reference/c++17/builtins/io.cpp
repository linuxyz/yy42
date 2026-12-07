#include "builtins/registry.hpp"
#include <cstdio>
#include <fstream>
#include <iomanip>
#include <cwctype>
#include <sys/stat.h>
#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif

namespace y1 {
enum class Operation_io_out { out, err };
template <Operation_io_out operation> static BuiltinResults impl_out(BuiltinContext &ctx) {
    auto &os = operation == Operation_io_out::out ? std::cout : std::cerr;
    if (ctx.args()[0].type->kind == Kind::Str)
        os << ctx.text(0);
    else
        os << ctx.args()[0].integer.str();
    if (!os)
        fail(ctx.location(), "output failed");
    return {};
}

static BuiltinResults impl_in(BuiltinContext &ctx) {
    std::string line;
    char c;bool any=false;
    while(std::cin.get(c)){any=true;if(c=='\n')break;if(c=='\r'){if(std::cin.peek()=='\n')std::cin.get();break;}line+=c;}
    if(!any){if(!std::cin.eof())fail(ctx.location(),"input failed");return {ctx.utf8_string(""),ctx.boolean(false)};}
    return {ctx.utf8_string(line), ctx.boolean(true)};
}

static BuiltinResults impl_assert(BuiltinContext &ctx) {
    if (!ctx.args()[0].boolean)
        fail(ctx.location(), ctx.args().size() > 1 ? ctx.text(1) : "assertion failed");
    return {};
}

void register_io(BuiltinRegistry &registry) {
    registry.add("", "fn in() (str, bool);", &impl_in,
                 Effects::MayFail | Effects::InputOutput | Effects::Allocate);
    registry.add("", "fn out(const str value);", &impl_out<Operation_io_out::out>,
                 Effects::MayFail | Effects::InputOutput);
    registry.add("", "fn out(i32 value);", &impl_out<Operation_io_out::out>,
                 Effects::MayFail | Effects::InputOutput);
    registry.add("", "fn err(const str value);", &impl_out<Operation_io_out::err>,
                 Effects::MayFail | Effects::InputOutput);
    registry.add("", "fn err(i32 value);", &impl_out<Operation_io_out::err>,
                 Effects::MayFail | Effects::InputOutput);
    registry.add("", "fn assert(bool condition);", &impl_assert, Effects::MayFail);
    registry.add("", "fn assert(bool condition, const str message);", &impl_assert,
                 Effects::MayFail);
}
} // namespace y1
