#include "builtins/registry.hpp"

namespace y1 {
const std::vector<std::string> &BuiltinContext::script_arguments() const {
    return vm_.program.script_args;
}
const std::string &BuiltinContext::name() const {
    return spec_.name;
}
size_t BuiltinContext::result_count() const {
    return spec_.results.size();
}
BuiltinContext::BuiltinContext(VM &vm, const BuiltinSpec &spec, const std::vector<Value> &args,
                               const std::vector<std::optional<Place>> &places, const Loc &location)
    : vm_(vm), spec_(spec), args_(args), places_(places), location_(location) {}
TP BuiltinContext::type(const std::string &name) const {
    return vm_.program.named(name);
}
TP BuiltinContext::array(TP element, std::vector<int64_t> shape) const {
    return vm_.program.array(element, std::move(shape));
}
Value BuiltinContext::defaults(TP type) {
    return vm_.defaults(type);
}
Value BuiltinContext::integer(Integer n, TP type, const Loc &p) {
    return vm_.integer(std::move(n), type, p);
}
Value BuiltinContext::convert(Value v, TP type, const Loc &p) {
    return vm_.convert(std::move(v), type, p);
}
Value BuiltinContext::string(const std::u32string &text) {
    for (uint32_t c : text)
        if (c > 0x10ffff || (c >= 0xd800 && c <= 0xdfff))
            fail(location_, "invalid Unicode scalar");
    return vm_.string(text);
}
Value BuiltinContext::integer(int64_t n, TP t) {
    return vm_.integer(Integer(n), t ? t : type("i32"), location_);
}
Value BuiltinContext::boolean(bool b) {
    Value v;
    v.type = type("bool");
    v.boolean = b;
    return v;
}
Value BuiltinContext::floating(double d, TP t) {
    Value v;
    v.type = t ? t : type("f64");
    v.real = v.type->bits == 32 ? float(d) : d;
    if (!std::isfinite(v.real))
        fail(location_, "non-finite numeric result");
    if (v.real == 0)
        v.real = 0;
    return v;
}
Value BuiltinContext::character(uint32_t c) {
    if (c > 0x110000 || (c >= 0xd800 && c <= 0xdfff))
        fail(location_, "invalid Unicode scalar");
    Value v;
    v.type = type("char");
    v.character = c;
    return v;
}
Value BuiltinContext::utf8_string(const std::string &text) {
    return vm_.string(decode_utf8(text));
}
Value BuiltinContext::bytes(const std::string &text) {
    auto v = defaults(array(type("u8"), {-2}));
    for (uint8_t c : text) {
        auto cell = std::make_shared<Slot>();
        cell->value = integer(c, type("u8"));
        v.aggregate->items.push_back(cell);
    }
    v.aggregate->shape = {int64_t(text.size())};
    return v;
}
std::string BuiltinContext::text(size_t i) const {
    return utf8(scalars(args_.at(i).text));
}
int64_t BuiltinContext::integer_arg(size_t i) const {
    return args_.at(i).integer.signed64();
}
fs::path BuiltinContext::path(size_t i) const {
    auto value = text(i);
    if (value.find('\0') != std::string::npos)
        fail(location_, "path contains NUL");
    return fs::u8path(value);
}
void BuiltinContext::assign(size_t i, const Value &value) {
    if (i >= spec_.params.size() || spec_.params[i].constant ||
        !has_effect(spec_.effects, Effects::MutateArgument))
        fail(location_, "builtin attempted undeclared parameter mutation");
    if (i < places_.size() && places_[i])
        vm_.write(*places_[i], value, location_);
}
std::mt19937_64 &BuiltinContext::random() {
    if (!has_effect(spec_.effects, Effects::RandomState))
        fail(location_, "builtin accessed undeclared random state");
    return vm_.random_engine;
}
Value BuiltinContext::manage(const std::string &kind, std::shared_ptr<void> state, void *pointer,
                             std::function<void()> release) {
    if (!has_effect(spec_.effects, Effects::Allocate))
        fail(location_, "builtin created undeclared resource");
    auto value = vm_.object(type("class"));
    auto &object = vm_.get(value.object, location_);
    object.native_kind = kind;
    object.native_state = std::move(state);
    object.pointer = pointer;
    object.managed = true;
    object.native_release = std::move(release);
    return value;
}
std::shared_ptr<void> BuiltinContext::handle_state(const Value &value, const std::string &kind) {
    auto &object = vm_.get(value.object, location_);
    if (object.native_kind != kind)
        fail(location_, kind + " handle required");
    return object.native_state;
}

} // namespace y1
