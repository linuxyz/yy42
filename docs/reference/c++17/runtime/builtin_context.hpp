#pragma once
#include "y1.hpp"

namespace y1 {
// Host implementations use this interface; they never access VM internals.
class BuiltinContext {
    VM &vm_;
    const BuiltinSpec &spec_;
    const std::vector<Value> &args_;
    const std::vector<std::optional<Place>> &places_;
    const Loc &location_;

  public:
    BuiltinContext(VM &, const BuiltinSpec &, const std::vector<Value> &,
                   const std::vector<std::optional<Place>> &, const Loc &);
    const std::vector<Value> &args() const {
        return args_;
    }
    const Loc &location() const {
        return location_;
    }
    const std::string &name() const;
    size_t result_count() const;
    TP type(const std::string &) const;
    TP array(TP, std::vector<int64_t>) const;
    Value defaults(TP);
    Value integer(Integer, TP, const Loc &);
    Value convert(Value, TP, const Loc &);
    Value string(const std::u32string &);
    Value integer(int64_t, TP = nullptr);
    Value boolean(bool);
    Value floating(double, TP = nullptr);
    Value character(uint32_t);
    Value utf8_string(const std::string &);
    Value bytes(const std::string &);
    std::string text(size_t) const;
    int64_t integer_arg(size_t) const;
    const std::vector<std::string> &script_arguments() const;
    fs::path path(size_t) const;
    void assign(size_t, const Value &);
    std::mt19937_64 &random();
    Value manage(const std::string &, std::shared_ptr<void>, void *, std::function<void()>);
    std::shared_ptr<void> handle_state(const Value &, const std::string &);
    template <class T> std::shared_ptr<T> handle(const Value &v, const std::string &kind) {
        return std::static_pointer_cast<T>(handle_state(v, kind));
    }
};

} // namespace y1
