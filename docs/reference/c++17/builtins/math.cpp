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
enum class Operation_math_hex { hex, oct };
template <Operation_math_hex operation> static BuiltinResults impl_hex(BuiltinContext &ctx) {

    std::string input = ctx.text(0);
    int base = operation == Operation_math_hex::hex ? 16 : 8;
    size_t first = 0;
    if (operation == Operation_math_hex::oct) {
        first = input.find_first_not_of(" \t\r\n\f\v");
        if (first == std::string::npos)
            fail(ctx.location(), "oct requires digits");
    }
    auto prefix = [&](char letter) {
        return first < input.size() &&
               (input[first] == letter || input[first] == char(letter - 'a' + 'A'));
    };
    if (first + 1 < input.size() && input[first] == '0' &&
        (input[first + 1] == 'x' || input[first + 1] == 'X' ||
         (operation == Operation_math_hex::oct &&
          (input[first + 1] == 'b' || input[first + 1] == 'B' || input[first + 1] == 'o' ||
           input[first + 1] == 'O'))))
        ++first;
    if (prefix('x')) {
        base = 16;
        ++first;
    } else if (operation == Operation_math_hex::oct && prefix('b')) {
        base = 2;
        ++first;
    } else if (operation == Operation_math_hex::oct && prefix('o')) {
        base = 8;
        ++first;
    }
    bool digit = false, separator = false;
    for (size_t i = first; i < input.size(); ++i) {
        char c = input[i];
        if (c == '_') {
            if (!digit || separator || i + 1 == input.size())
                fail(ctx.location(), ctx.name() + " has invalid digit separator");
            separator = true;
            continue;
        }
        int value = c >= '0' && c <= '9'   ? c - '0'
                    : c >= 'a' && c <= 'f' ? c - 'a' + 10
                    : c >= 'A' && c <= 'F' ? c - 'A' + 10
                                           : -1;
        if (value < 0 || value >= base)
            fail(ctx.location(), ctx.name() + " has invalid digit");
        digit = true;
        separator = false;
    }
    if (!digit)
        fail(ctx.location(), ctx.name() + " requires digits");
    return {
        ctx.integer(Integer::parse(input.substr(first), base), ctx.type("u64"), ctx.location())};
}

static BuiltinResults impl_abs(BuiltinContext &ctx) {

    if (ctx.args()[0].type->kind == Kind::Int)
        return {ctx.integer(ctx.args()[0].integer.negative ? -ctx.args()[0].integer
                                                           : ctx.args()[0].integer,
                            ctx.args()[0].type, ctx.location())};
    return {ctx.floating(std::abs(ctx.args()[0].real), ctx.args()[0].type)};
}

static BuiltinResults impl_int(BuiltinContext &ctx) {

    if (ctx.args()[0].type->kind == Kind::Str) {
        auto input = ctx.text(0);
        size_t first = !input.empty() && (input[0] == '+' || input[0] == '-') ? 1 : 0;
        bool digit = false, separator = false;
        for (size_t i = first; i < input.size(); ++i) {
            char c = input[i];
            if (c == '_') {
                if (!digit || separator || i + 1 == input.size())
                    fail(ctx.location(), "int has invalid digit separator");
                separator = true;
                continue;
            }
            if (c < '0' || c > '9')
                fail(ctx.location(), "int requires a decimal integer string");
            digit = true;
            separator = false;
        }
        if (!digit)
            fail(ctx.location(), "int requires digits");
        return {ctx.integer(Integer::parse(input, 10), ctx.type("i64"), ctx.location())};
    }
    return {ctx.convert(ctx.args()[0], ctx.type("i64"), ctx.location())};
}

static double impl_sin(BuiltinContext &, double value) {
    return std::sin(value);
}

static double impl_cos(BuiltinContext &, double value) {
    return std::cos(value);
}

static double impl_sqrt(BuiltinContext &ctx, double value) {
    if (value < 0)
        fail(ctx.location(), "sqrt requires a nonnegative argument");
    return std::sqrt(value);
}

static double impl_exp(BuiltinContext &, double value) {
    return std::exp(value);
}

static double impl_log(BuiltinContext &ctx, double value) {
    if (value <= 0)
        fail(ctx.location(), "log requires a positive argument");
    return std::log(value);
}

static double impl_floor(BuiltinContext &, double value) {
    return std::floor(value);
}

static double impl_ceil(BuiltinContext &, double value) {
    return std::ceil(value);
}

static double impl_atan2(BuiltinContext &, double y, double x) {
    return y == 0 && x == 0 ? 0 : std::atan2(y, x);
}

static BuiltinResults impl_srand(BuiltinContext &ctx) {
    ctx.random().seed(ctx.args()[0].integer.low());
    return {};
}

static BuiltinResults impl_rand(BuiltinContext &ctx) {

    double limit = ctx.args().empty() ? 1 : ctx.args()[0].real;
    if (!(limit > 0))
        fail(ctx.location(), "rand bound must be positive");
    double result = std::generate_canonical<double, 53>(ctx.random()) * limit;
    if (result >= limit)
        result = std::nextafter(limit, 0.0);
    return {ctx.floating(result)};
}

void register_math(BuiltinRegistry &registry) {
    registry.add("", "fn hex(const str text) u64;", &impl_hex<Operation_math_hex::hex>,
                 Effects::MayFail);
    registry.add("", "fn oct(const str text) u64;", &impl_hex<Operation_math_hex::oct>,
                 Effects::MayFail);
    registry.scalar("", "sin", &impl_sin, Effects::MayFail);
    registry.scalar("", "cos", &impl_cos, Effects::MayFail);
    registry.scalar("", "sqrt", &impl_sqrt, Effects::MayFail);
    registry.scalar("", "exp", &impl_exp, Effects::MayFail);
    registry.scalar("", "log", &impl_log, Effects::MayFail);
    registry.scalar("", "floor", &impl_floor, Effects::MayFail);
    registry.scalar("", "ceil", &impl_ceil, Effects::MayFail);
    registry.scalar("", "atan2", &impl_atan2, Effects::MayFail);
    registry.add("", "fn int(f64 value) i64;", &impl_int, Effects::MayFail);
    registry.add("", "fn int(const str text) i64;", &impl_int, Effects::MayFail);
    registry.add("", "fn abs(i8 value) i8;", &impl_abs, Effects::MayFail);
    registry.add("", "fn int(i8 value) i64;", &impl_int, Effects::MayFail);
    registry.add("", "fn abs(i16 value) i16;", &impl_abs, Effects::MayFail);
    registry.add("", "fn int(i16 value) i64;", &impl_int, Effects::MayFail);
    registry.add("", "fn abs(i32 value) i32;", &impl_abs, Effects::MayFail);
    registry.add("", "fn int(i32 value) i64;", &impl_int, Effects::MayFail);
    registry.add("", "fn abs(i64 value) i64;", &impl_abs, Effects::MayFail);
    registry.add("", "fn int(i64 value) i64;", &impl_int, Effects::MayFail);
    registry.add("", "fn abs(i128 value) i128;", &impl_abs, Effects::MayFail);
    registry.add("", "fn int(i128 value) i64;", &impl_int, Effects::MayFail);
    registry.add("", "fn abs(i256 value) i256;", &impl_abs, Effects::MayFail);
    registry.add("", "fn int(i256 value) i64;", &impl_int, Effects::MayFail);
    registry.add("", "fn abs(u8 value) u8;", &impl_abs, Effects::MayFail);
    registry.add("", "fn int(u8 value) i64;", &impl_int, Effects::MayFail);
    registry.add("", "fn abs(u16 value) u16;", &impl_abs, Effects::MayFail);
    registry.add("", "fn int(u16 value) i64;", &impl_int, Effects::MayFail);
    registry.add("", "fn abs(u32 value) u32;", &impl_abs, Effects::MayFail);
    registry.add("", "fn int(u32 value) i64;", &impl_int, Effects::MayFail);
    registry.add("", "fn abs(u64 value) u64;", &impl_abs, Effects::MayFail);
    registry.add("", "fn int(u64 value) i64;", &impl_int, Effects::MayFail);
    registry.add("", "fn abs(u128 value) u128;", &impl_abs, Effects::MayFail);
    registry.add("", "fn int(u128 value) i64;", &impl_int, Effects::MayFail);
    registry.add("", "fn abs(u256 value) u256;", &impl_abs, Effects::MayFail);
    registry.add("", "fn int(u256 value) i64;", &impl_int, Effects::MayFail);
    registry.add("", "fn abs(f32 value) f32;", &impl_abs, Effects::MayFail);
    registry.add("", "fn abs(f64 value) f64;", &impl_abs, Effects::MayFail);
    registry.add("", "fn rand() f64;", &impl_rand, Effects::MayFail | Effects::RandomState);
    registry.add("", "fn rand(f64 upper) f64;", &impl_rand,
                 Effects::MayFail | Effects::RandomState);
    registry.add("", "fn srand(u64 seed);", &impl_srand, Effects::MayFail | Effects::RandomState);
}
} // namespace y1
