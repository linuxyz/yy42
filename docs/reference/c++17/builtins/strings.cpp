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
#include "case.inc"
template <size_t N> static std::u32string mapped(uint32_t c, const CaseEntry (&table)[N]) {
    auto i = std::lower_bound(std::begin(table), std::end(table), c,
                              [](const CaseEntry &a, uint32_t b) { return a.code < b; });
    return i != std::end(table) && i->code == c ? std::u32string(i->text)
                                                : std::u32string(1, char32_t(c));
}
static BuiltinResults impl_length(BuiltinContext &ctx) {
    return {ctx.integer(int64_t(scalars(ctx.args()[0].text).size()))};
}

static BuiltinResults impl_chr(BuiltinContext &ctx) {
    return {ctx.convert(ctx.args()[0], ctx.type("char"), ctx.location())};
}

static BuiltinResults impl_ord(BuiltinContext &ctx) {
    uint32_t c;
    if (ctx.args()[0].type->kind == Kind::Char)
        c = ctx.args()[0].character;
    else {
        auto s = scalars(ctx.args()[0].text);
        if (s.empty())
            fail(ctx.location(), "ord requires nonempty string");
        c = uint32_t(s[0]);
    }
    if (c == 0x110000)
        fail(ctx.location(), "empty character has no ordinal");
    return {ctx.integer(c, ctx.type("u32"))};
}

enum class Operation_strings_lc { lc, uc, fc, lcfirst, ucfirst };
template <Operation_strings_lc operation> static BuiltinResults impl_lc(BuiltinContext &ctx) {
    auto s = scalars(ctx.args()[0].text);
    std::u32string out;
    for (size_t i = 0; i < s.size(); ++i) {
        if (i > 0 && (operation == Operation_strings_lc::lcfirst ||
                      operation == Operation_strings_lc::ucfirst)) {
            out += s[i];
            continue;
        }
        if (operation == Operation_strings_lc::lc || operation == Operation_strings_lc::lcfirst)
            out += mapped(s[i], case_lower);
        else if (operation == Operation_strings_lc::uc)
            out += mapped(s[i], case_upper);
        else if (operation == Operation_strings_lc::ucfirst)
            out += mapped(s[i], case_title);
        else
            out += mapped(s[i], case_casefold);
    }
    return {ctx.string(out)};
}

static BuiltinResults impl_reverse(BuiltinContext &ctx) {
    auto s = scalars(ctx.args()[0].text);
    std::reverse(s.begin(), s.end());
    return {ctx.string(s)};
}

static BuiltinResults impl_substr(BuiltinContext &ctx) {
    auto s = scalars(ctx.args()[0].text);
    int64_t start = ctx.integer_arg(1);
    if (start < 0)
        start += int64_t(s.size());
    if (start < 0 || start > int64_t(s.size()))
        fail(ctx.location(), "substring offset out of bounds");
    int64_t count = ctx.args().size() > 2 ? ctx.integer_arg(2) : int64_t(s.size()) - start;
    if (count < 0)
        count = int64_t(s.size()) - start + count;
    if (count < 0)
        fail(ctx.location(), "substring end precedes start");
    return {ctx.string(s.substr(size_t(start), size_t(count)))};
}

enum class Operation_strings_index { index, rindex };
template <Operation_strings_index operation> static BuiltinResults impl_index(BuiltinContext &ctx) {
    auto s = scalars(ctx.args()[0].text), needle = scalars(ctx.args()[1].text);
    int64_t start = ctx.args().size() > 2                         ? ctx.integer_arg(2)
                    : operation == Operation_strings_index::index ? 0
                                                                  : int64_t(s.size());
    if (start < 0)
        start = 0;
    size_t pos = operation == Operation_strings_index::index ? s.find(needle, size_t(start))
                                                             : s.rfind(needle, size_t(start));
    return {ctx.integer(pos == std::u32string::npos ? -1 : int64_t(pos))};
}

enum class Operation_strings_chop { chop, chomp };
template <Operation_strings_chop operation> static BuiltinResults impl_chop(BuiltinContext &ctx) {
    auto s = scalars(ctx.args()[0].text);
    uint32_t c = 0x110000;
    int removed = 0;
    if (operation == Operation_strings_chop::chop) {
        if (!s.empty()) {
            c = uint32_t(s.back());
            s.pop_back();
        }
    } else if (!s.empty() && (s.back() == U'\n' || s.back() == U'\r')) {
        char32_t last = s.back();
        s.pop_back();
        removed = 1;
        if (last == U'\n' && !s.empty() && s.back() == U'\r') {
            s.pop_back();
            ++removed;
        }
    }
    ctx.assign(0, ctx.string(s));
    return {operation == Operation_strings_chop::chop ? ctx.character(c) : ctx.integer(removed)};
}

static BuiltinResults impl_sprintf(BuiltinContext &ctx) {
    std::string fmt = ctx.text(0), out;
    bool used = false;
    for (size_t i = 0; i < fmt.size(); ++i) {
        if (fmt[i] != '%') {
            out += fmt[i];
            continue;
        }
        if (++i == fmt.size())
            fail(ctx.location(), "incomplete format");
        if (fmt[i] == '%') {
            out += '%';
            continue;
        }
        if (used)
            fail(ctx.location(), "sprintf expects exactly one conversion");
        used = true;
        std::string width;
        while (i < fmt.size() &&
               (std::isdigit(uint8_t(fmt[i])) || fmt[i] == '.' || fmt[i] == '-' || fmt[i] == '+'))
            width += fmt[i++];
        if (i == fmt.size())
            fail(ctx.location(), "incomplete format");
        char spec = fmt[i];
        std::ostringstream os;
        if (!width.empty()) {
            auto dot = width.find('.');
            try {
                if (dot != std::string::npos)
                    os << std::setprecision(std::stoi(width.substr(dot + 1)));
                if (dot != 0) {
                    int w = std::stoi(width.substr(0, dot));
                    if (std::abs(w) > 100000)
                        fail(ctx.location(), "format width too large");
                    if (w < 0)
                        os << std::left;
                    if (width[0] == '0')
                        os << std::setfill('0');
                    os << std::setw(std::abs(w));
                }
            } catch (const std::invalid_argument &) {
                fail(ctx.location(), "invalid format width");
            }
        }
        if (spec == 's' && ctx.args()[1].type->kind == Kind::Str)
            os << ctx.text(1);
        else if (spec == 'c' && ctx.args()[1].type->kind == Kind::Char)
            os << utf8(std::u32string(1, char32_t(ctx.args()[1].character)));
        else if ((spec == 'd' || spec == 'i') && ctx.args()[1].type->kind == Kind::Int)
            os << ctx.args()[1].integer.str();
        else if ((spec == 'x' || spec == 'X' || spec == 'o') &&
                 ctx.args()[1].type->kind == Kind::Int) {
            if (spec == 'X')
                os << std::uppercase;
            os << (spec == 'o' ? std::oct : std::hex) << ctx.args()[1].integer.low();
        } else if ((spec == 'f' || spec == 'e' || spec == 'g') &&
                   ctx.args()[1].type->kind == Kind::Float) {
            if (spec == 'f')
                os << std::fixed;
            else if (spec == 'e')
                os << std::scientific;
            os << ctx.args()[1].real;
        } else
            fail(ctx.location(), "format/type mismatch");
        out += os.str();
    }
    return {ctx.utf8_string(out)};
}

static BuiltinResults impl_join(BuiltinContext &ctx) {
    const auto &separator = ctx.args()[0].text;
    const auto &items = ctx.args()[1].aggregate->items;
    uint64_t units = 0;
    for (size_t i = 0; i < items.size(); ++i) {
        units += items[i]->value.text.size();
        if (i) units += separator.size();
        if (units > uint64_t(INT32_MAX)) fail(ctx.location(), "string length overflow");
    }
    std::u32string result;
    result.reserve(size_t(units));
    auto between = scalars(separator);
    for (size_t i = 0; i < items.size(); ++i) {
        if (i) result += between;
        result += scalars(items[i]->value.text);
    }
    return {ctx.string(result)};
}

void register_strings(BuiltinRegistry &registry) {
    registry.add("", "fn join(const str separator, const str[] pieces) str;", &impl_join,
                 Effects::MayFail | Effects::Allocate);
    registry.add("", "fn length(const str text) i32;", &impl_length, Effects::MayFail);
    registry.add("", "fn lc(const str text) str;", &impl_lc<Operation_strings_lc::lc>,
                 Effects::MayFail | Effects::Allocate);
    registry.add("", "fn uc(const str text) str;", &impl_lc<Operation_strings_lc::uc>,
                 Effects::MayFail | Effects::Allocate);
    registry.add("", "fn fc(const str text) str;", &impl_lc<Operation_strings_lc::fc>,
                 Effects::MayFail | Effects::Allocate);
    registry.add("", "fn lcfirst(const str text) str;", &impl_lc<Operation_strings_lc::lcfirst>,
                 Effects::MayFail | Effects::Allocate);
    registry.add("", "fn ucfirst(const str text) str;", &impl_lc<Operation_strings_lc::ucfirst>,
                 Effects::MayFail | Effects::Allocate);
    registry.add("", "fn reverse(const str text) str;", &impl_reverse,
                 Effects::MayFail | Effects::Allocate);
    registry.add("", "fn chr(u32 value) char;", &impl_chr, Effects::MayFail);
    registry.add("", "fn chr(i64 value) char;", &impl_chr, Effects::MayFail);
    registry.add("", "fn ord(char value) u32;", &impl_ord, Effects::MayFail);
    registry.add("", "fn ord(const str value) u32;", &impl_ord, Effects::MayFail);
    registry.add("", "fn substr(const str text, i32 offset) str;", &impl_substr,
                 Effects::MayFail | Effects::Allocate);
    registry.add("", "fn substr(const str text, i32 offset, i32 count) str;", &impl_substr,
                 Effects::MayFail | Effects::Allocate);
    registry.add("", "fn index(const str text, const str needle) i32;",
                 &impl_index<Operation_strings_index::index>, Effects::MayFail);
    registry.add("", "fn index(const str text, const str needle, i32 start) i32;",
                 &impl_index<Operation_strings_index::index>, Effects::MayFail);
    registry.add("", "fn rindex(const str text, const str needle) i32;",
                 &impl_index<Operation_strings_index::rindex>, Effects::MayFail);
    registry.add("", "fn rindex(const str text, const str needle, i32 start) i32;",
                 &impl_index<Operation_strings_index::rindex>, Effects::MayFail);
    registry.add("", "fn chop(str text) char;", &impl_chop<Operation_strings_chop::chop>,
                 Effects::MayFail | Effects::Allocate | Effects::MutateArgument);
    registry.add("", "fn chomp(str text) i32;", &impl_chop<Operation_strings_chop::chomp>,
                 Effects::MayFail | Effects::Allocate | Effects::MutateArgument);
    registry.add("", "fn sprintf(const str format, i64 value) str;", &impl_sprintf,
                 Effects::MayFail | Effects::Allocate);
    registry.add("", "fn sprintf(const str format, f64 value) str;", &impl_sprintf,
                 Effects::MayFail | Effects::Allocate);
    registry.add("", "fn sprintf(const str format, const str value) str;", &impl_sprintf,
                 Effects::MayFail | Effects::Allocate);
    registry.add("", "fn sprintf(const str format, char value) str;", &impl_sprintf,
                 Effects::MayFail | Effects::Allocate);
}
} // namespace y1
