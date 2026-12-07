#pragma once
#include "y1.hpp"
#include "runtime/builtin_context.hpp"
#include <tuple>
#include <type_traits>

namespace y1 {

enum class Effects : uint32_t {
    None = 0,
    MayFail = 1,
    Allocate = 2,
    MutateArgument = 4,
    InputOutput = 8,
    FileSystem = 16,
    Network = 32,
    RandomState = 64,
    Process = 128
};
inline Effects operator|(Effects a, Effects b) {
    return Effects(uint32_t(a) | uint32_t(b));
}
inline bool has_effect(Effects value, Effects flag) {
    return (uint32_t(value) & uint32_t(flag)) != 0;
}

class BuiltinContext;
using BuiltinResults = std::vector<Value>;
using BuiltinHandler = std::function<BuiltinResults(BuiltinContext &)>;

struct BuiltinSpec {
    std::string module, name, declaration, identity;
    std::vector<Param> params;
    std::vector<TP> results;
    Effects effects = Effects::MayFail;
    BuiltinHandler handler;
};

class BuiltinRegistry {
    Program &program_;
    std::vector<std::unique_ptr<BuiltinSpec>> entries_;

  public:
    explicit BuiltinRegistry(Program &p) : program_(p) {}
    const BuiltinSpec &add(const std::string &module, const std::string &declaration,
                           BuiltinHandler, Effects = Effects::MayFail);
    template <class R, class... A>
    const BuiltinSpec &scalar(const std::string &, const std::string &,
                              R (*)(BuiltinContext &, A...), Effects = Effects::MayFail);
    const BuiltinSpec *find(const std::string &, const Function &) const;
    bool has_module(const std::string &) const;
    const auto &entries() const {
        return entries_;
    }
    void write_json(std::ostream &) const;
    void write_modules(const fs::path &) const;
};

namespace builtin_detail {
template <class T> struct Tuple : std::false_type {};
template <class... T> struct Tuple<std::tuple<T...>> : std::true_type {};
template <class T> std::string type_name() {
    if constexpr (std::is_same_v<T, bool>)
        return "bool";
    else if constexpr (std::is_same_v<T, char32_t>)
        return "char";
    else if constexpr (std::is_same_v<T, float>)
        return "f32";
    else if constexpr (std::is_same_v<T, double>)
        return "f64";
    else if constexpr (std::is_same_v<T, std::string> || std::is_same_v<T, std::u32string>)
        return "str";
    else if constexpr (std::is_integral_v<T>)
        return std::string(std::is_signed_v<T> ? "i" : "u") + std::to_string(sizeof(T) * 8);
    else {
        static_assert(!std::is_same_v<T, T>, "Use a raw builtin signature for this host type");
    }
}
template <class T> T argument(BuiltinContext &c, size_t i) {
    if constexpr (std::is_same_v<T, bool>)
        return c.args()[i].boolean;
    else if constexpr (std::is_same_v<T, char32_t>)
        return char32_t(c.args()[i].character);
    else if constexpr (std::is_same_v<T, std::string>)
        return c.text(i);
    else if constexpr (std::is_same_v<T, std::u32string>)
        return scalars(c.args()[i].text);
    else if constexpr (std::is_floating_point_v<T>)
        return T(c.args()[i].real);
    else if constexpr (std::is_signed_v<T>)
        return T(c.args()[i].integer.signed64());
    else
        return T(c.args()[i].integer.low());
}
template <class T> Value result(BuiltinContext &c, T value) {
    if constexpr (std::is_same_v<T, bool>)
        return c.boolean(value);
    else if constexpr (std::is_same_v<T, char32_t>)
        return c.character(uint32_t(value));
    else if constexpr (std::is_same_v<T, std::string>)
        return c.utf8_string(value);
    else if constexpr (std::is_same_v<T, std::u32string>)
        return c.string(value);
    else if constexpr (std::is_floating_point_v<T>)
        return c.floating(value, c.type(type_name<T>()));
    else
        return c.integer(Integer::parse(std::to_string(value)), c.type(type_name<T>()),
                         c.location());
}
template <class T, size_t... I> std::string tuple_name(std::index_sequence<I...>) {
    std::string text;
    ((text += (I ? ", " : "") + type_name<std::tuple_element_t<I, T>>()), ...);
    return "(" + text + ")";
}
template <class T> std::string result_name() {
    if constexpr (std::is_void_v<T>)
        return "";
    else if constexpr (Tuple<T>::value)
        return " " + tuple_name<T>(std::make_index_sequence<std::tuple_size_v<T>>{});
    else
        return " " + type_name<T>();
}
template <class R, class... A, size_t... I>
BuiltinResults invoke(R (*function)(BuiltinContext &, A...), BuiltinContext &c,
                      std::index_sequence<I...>) {
    // Materialize in language order; native C++ argument evaluation order varies.
    std::tuple<A...> args{argument<A>(c, I)...};
    if constexpr (std::is_void_v<R>) {
        std::apply([&](A... values) { function(c, values...); }, args);
        return {};
    } else {
        auto value = std::apply([&](A... values) { return function(c, values...); }, args);
        if constexpr (Tuple<R>::value) {
            return std::apply([&](auto... values) { return BuiltinResults{result(c, values)...}; },
                              value);
        } else
            return {result(c, value)};
    }
}
} // namespace builtin_detail

template <class R, class... A>
const BuiltinSpec &BuiltinRegistry::scalar(const std::string &module, const std::string &name,
                                           R (*function)(BuiltinContext &, A...), Effects effects) {
    static_assert(((!std::is_reference_v<A>) && ...),
                  "Writable bindings use BuiltinContext::assign");
    if (!function)
        throw std::logic_error("builtin has no handler: " + name);
    std::string params;
    size_t index = 0;
    [[maybe_unused]] auto parameter = [&](std::string type) {
        if (index)
            params += ", ";
        params += (type == "str" ? "const " : "") + type + " arg" + std::to_string(index++);
    };
    (parameter(builtin_detail::type_name<A>()), ...);
    return add(
        module, "fn " + name + "(" + params + ")" + builtin_detail::result_name<R>() + ";",
        [function](BuiltinContext &c) {
            return builtin_detail::invoke(function, c, std::index_sequence_for<A...>{});
        },
        effects);
}

void register_math(BuiltinRegistry &);
void register_strings(BuiltinRegistry &);
void register_io(BuiltinRegistry &);
void register_filesystem(BuiltinRegistry &);
void register_sockets(BuiltinRegistry &);
void register_process(BuiltinRegistry &);

} // namespace y1
