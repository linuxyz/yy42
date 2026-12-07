#include "builtins/registry.hpp"
#include <fstream>
#include <iomanip>

namespace y1 {

Program::~Program() = default;

void Program::builtins() {
    builtin_registry = std::make_unique<BuiltinRegistry>(*this);
    register_io(*builtin_registry);
    register_strings(*builtin_registry);
    register_math(*builtin_registry);
    register_filesystem(*builtin_registry);
    register_sockets(*builtin_registry);
    register_process(*builtin_registry);
}

const BuiltinSpec &BuiltinRegistry::add(const std::string &module, const std::string &declaration,
                                        BuiltinHandler handler, Effects effects) {
    if (!handler)
        throw std::logic_error("builtin has no handler: " + declaration);
    std::vector<std::unique_ptr<Function>> parsed;
    auto tree = Parser(lex("extern {" + declaration + "}", "<builtin>"), parsed).parse();
    if (parsed.size() != 1 || tree->body.size() != 1)
        throw std::logic_error("builtin registration requires one function declaration");
    auto function = std::move(parsed[0]);
    auto spec = std::make_unique<BuiltinSpec>();
    spec->module = module;
    spec->name = function->name;
    spec->declaration = declaration;
    spec->identity = (module.empty() ? "" : module + ".") + spec->name;
    spec->effects = effects;
    spec->handler = std::move(handler);
    for (auto &param : function->params) {
        if (param.initial)
            throw std::logic_error("builtin defaults require explicit overloads");
        param.type = program_.resolve(param.syntax);
        spec->params.push_back(param);
        if (param.type->composite() && !param.constant &&
            !has_effect(effects, Effects::MutateArgument))
            throw std::logic_error("writable builtin parameter requires MutateArgument: " +
                                   spec->identity);
    }
    for (auto &result : function->result_syntax)
        spec->results.push_back(program_.resolve(result));
    function->results = spec->results;
    for (auto &existing : entries_) {
        if (existing->module != module || existing->name != spec->name ||
            existing->params.size() != spec->params.size() ||
            existing->results.size() != spec->results.size())
            continue;
        bool duplicate = true;
        for (size_t i = 0; i < spec->params.size(); ++i)
            if (!same(existing->params[i].type, spec->params[i].type))
                duplicate = false;
        for (size_t i = 0; i < spec->results.size(); ++i)
            if (!same(existing->results[i], spec->results[i]))
                duplicate = false;
        if (duplicate)
            throw std::logic_error("duplicate builtin signature: " + spec->identity);
    }
    const BuiltinSpec *result = spec.get();
    entries_.push_back(std::move(spec));
    if (module.empty()) {
        std::vector<TP> types;
        for (auto &param : function->params)
            types.push_back(param.type);
        std::vector<bool> readonly;
        for (auto &param : function->params) readonly.push_back(param.constant);
        function->type = program_.fn_type(types, function->results, readonly);
        function->external = false;
        function->builtin = result;
        function->sequence = program_.functions.size();
        auto symbol = program_.declare(program_.prelude, function->name, Symbol::Functions, {});
        symbol->declared = true;
        symbol->functions.push_back(function.get());
        program_.functions.push_back(std::move(function));
    }
    return *result;
}

const BuiltinSpec *BuiltinRegistry::find(const std::string &module, const Function &f) const {
    for (auto &entry : entries_) {
        if (entry->module != module || entry->name != f.name ||
            entry->params.size() != f.params.size() || entry->results.size() != f.results.size())
            continue;
        bool matches = true;
        for (size_t i = 0; i < f.params.size(); ++i)
            if (!same(f.params[i].type, entry->params[i].type) ||
                f.params[i].constant != entry->params[i].constant)
                matches = false;
        for (size_t i = 0; i < f.results.size(); ++i)
            if (!same(f.results[i], entry->results[i]))
                matches = false;
        if (matches)
            return entry.get();
    }
    return nullptr;
}

bool BuiltinRegistry::has_module(const std::string &module) const {
    for (auto &entry : entries_)
        if (entry->module == module)
            return true;
    return false;
}

static void json_string(std::ostream &out, const std::string &text) {
    out << '"';
    for (unsigned char c : text) {
        if (c == '"' || c == '\\')
            out << '\\' << char(c);
        else if (c < 32)
            out << "\\u00" << std::hex << std::setw(2) << std::setfill('0') << int(c) << std::dec;
        else
            out << char(c);
    }
    out << '"';
}

void BuiltinRegistry::write_json(std::ostream &out) const {
    out << "[\n";
    bool first = true;
    for (auto &entry : entries_) {
        if (!first)
            out << ",\n";
        first = false;
        out << "  {\"module\":";
        json_string(out, entry->module);
        out << ",\"name\":";
        json_string(out, entry->name);
        out << ",\"signature\":";
        json_string(out, entry->declaration);
        out << ",\"effects\":" << uint32_t(entry->effects) << "}";
    }
    out << "\n]\n";
}

void BuiltinRegistry::write_modules(const fs::path &root) const {
    std::map<std::string, std::vector<std::string>> modules;
    for (auto &entry : entries_)
        if (!entry->module.empty())
            modules[entry->module].push_back(entry->declaration);
    for (auto &module : modules) {
        auto path = root / fs::u8path(module.first + ".y1");
        fs::create_directories(path.parent_path());
        std::ofstream output(path, std::ios::binary);
        if (!output)
            throw std::runtime_error("cannot write builtin module: " + path.u8string());
        output << "// coding: utf-8\n// Generated from the g0 builtin registry; do not "
                  "edit.\nextern {\n";
        for (auto &declaration : module.second)
            output << "    " << declaration << "\n";
        output << "}\n";
        if (!output)
            throw std::runtime_error("cannot write builtin module: " + path.u8string());
    }
}

std::vector<Value> VM::builtin(Function *function, const std::vector<Value> &args,
                               const std::vector<std::optional<Place>> &places,
                               const Loc &location) {
    const auto &spec = *function->builtin;
    if (args.size() != spec.params.size())
        fail(location, "builtin argument arity mismatch: " + spec.identity);
    for (size_t i = 0; i < args.size(); ++i)
        if (!same(args[i].type, spec.params[i].type))
            fail(location, "builtin argument type mismatch: " + spec.identity);
    BuiltinContext context(*this, spec, args, places, location);
    BuiltinResults result;
    try {
        result = spec.handler(context);
    } catch (const Error &) {
        throw;
    } catch (const std::bad_alloc &) {
        fail(location, "allocation failed");
    } catch (const std::exception &error) {
        fail(location, error.what());
    }
    if (result.size() != spec.results.size())
        fail(location, "builtin result arity mismatch: " + spec.identity);
    for (size_t i = 0; i < result.size(); ++i)
        if (!same(result[i].type, spec.results[i]))
            fail(location, "builtin result type mismatch: " + spec.identity);
    return result;
}
} // namespace y1
