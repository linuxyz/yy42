#include "builtins/registry.hpp"
#include <iostream>

using namespace y1;
static void require(bool value, const char *message) {
    if (!value)
        throw std::runtime_error(message);
}
template <class F> static void rejects(F action, const std::string &message) {
    try {
        action();
    } catch (const std::exception &e) {
        require(std::string(e.what()).find(message) != std::string::npos, e.what());
        return;
    }
    throw std::runtime_error("expected rejection: " + message);
}
static double twice(BuiltinContext &, double value) {
    return value * 2;
}
static std::tuple<int32_t, bool> pair_value(BuiltinContext &, int32_t value) {
    return {value, true};
}
static std::string echo(BuiltinContext &, std::string value) {
    return value;
}
static uint64_t identity(BuiltinContext &, uint64_t value) {
    return value;
}

int main() {
    try {
        Program program("lib");
        auto &registry = *program.builtin_registry;
        const auto initial = registry.entries().size();
        registry.scalar("", "test_twice", &twice);
        registry.scalar("", "test_pair", &pair_value);
        registry.scalar("", "test_echo", &echo);
        registry.scalar("", "test_u64", &identity);
        rejects([&] { registry.scalar("", "test_twice", &twice); }, "duplicate builtin signature");
        rejects([&] { registry.add("", "fn no_handler();", {}); }, "no handler");
        rejects(
            [&] {
                registry.add("", "fn bad_type(missing arg);",
                             [](BuiltinContext &) { return BuiltinResults{}; });
            },
            "unknown name");
        rejects(
            [&] {
                registry.add("", "fn bad_mutation(str arg);",
                             [](BuiltinContext &) { return BuiltinResults{}; });
            },
            "MutateArgument");
        rejects(
            [&] {
                registry.scalar("", "null_handler",
                                static_cast<double (*)(BuiltinContext &, double)>(nullptr));
            },
            "no handler");
        rejects(
            [&] {
                registry.add(
                    "", "fn test_echo(str value) str;",
                    [](BuiltinContext &c) { return BuiltinResults{c.utf8_string("x")}; },
                    Effects::MayFail | Effects::MutateArgument);
            },
            "duplicate builtin signature");
        require(registry.entries().size() == initial + 4,
                "failed registrations changed the registry");
        registry.add(
            "", "fn test_mutate(str target);",
            [](BuiltinContext &c) {
                c.assign(0, c.utf8_string("changed"));
                return BuiltinResults{};
            },
            Effects::MayFail | Effects::MutateArgument);
        registry.add("", "fn test_bad_result() bool;",
                     [](BuiltinContext &c) { return BuiltinResults{c.integer(1)}; });
        registry.add("", "fn test_bad_arity() bool;",
                     [](BuiltinContext &) { return BuiltinResults{}; });
        registry.add("", "fn test_bad_random();", [](BuiltinContext &c) {
            c.random();
            return BuiltinResults{};
        });
        registry.add("", "fn test_bad_resource() class;", [](BuiltinContext &c) {
            return BuiltinResults{c.manage("test", {}, nullptr, [] {})};
        });
        registry.add("", "fn test_bad_write(const str value);", [](BuiltinContext &c) {
            c.assign(0, c.utf8_string("bad"));
            return BuiltinResults{};
        });
        const BuiltinSpec *write_spec = nullptr;
        for (auto &entry : registry.entries())
            if (entry->module == "sys/fs" && entry->name == "write")
                write_spec = entry.get();
        require(write_spec != nullptr, "missing filesystem signature");
        Function probe;
        probe.name = "write";
        probe.params = write_spec->params;
        probe.results = write_spec->results;
        require(registry.find("sys/fs", probe) == write_spec,
                "exact system signature did not match");
        probe.params[1].constant = false;
        require(registry.find("sys/fs", probe) == nullptr, "system signature ignored const");
        auto module = program.repl_module();
        VM vm(program);
        auto run = [&](const std::string &source) {
            auto tree = program.check_repl(module, source, 1, false, [&] { vm.link(); });
            vm.run_repl(tree);
        };
        run("assert(test_twice(1.5)==3.0); i32 value; bool ok; value,ok=test_pair(7); "
            "assert(value==7 && ok); assert(test_echo(\"hello\")==\"hello\"); "
            "assert(test_u64(u64(18446744073709551615))==u64(18446744073709551615)); str "
            "text=\"original\"; test_mutate(text); assert(text==\"changed\"); test_mutate(*text); "
            "assert(text==\"changed\");");
        rejects([&] { run("test_bad_result();"); }, "result type mismatch");
        rejects([&] { run("test_bad_arity();"); }, "result arity mismatch");
        rejects([&] { run("test_bad_random();"); }, "undeclared random state");
        rejects([&] { run("test_bad_resource();"); }, "undeclared resource");
        rejects([&] { run("test_bad_write(text);"); }, "undeclared parameter mutation");
        vm.collect(true);
        std::cout << "builtin registry checks passed\n";
        return 0;
    } catch (const std::exception &e) {
        std::cerr << e.what() << "\n";
        return 1;
    }
}
