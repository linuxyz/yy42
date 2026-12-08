# 在 g0 添加内建函数

g0 的全局函数和解释器系统模块共享 `BuiltinRegistry`。每项注册同时提供模块、Y1 签名、处理函数与副作用。类型检查器绑定具体注册项，执行器直接调用处理函数。

g1 引导解释器的宿主适配代码也由这份注册表生成：`python tools/generate_g1_host.py` 更新 `g1/src/host.y1`，`--check` 检查是否同步。生成器负责显式参数转换、多返回值封装以及可写字符串参数回写。新增签名若使用当前适配器不支持的新类型，需同时扩展生成器；现有标量、字符串、字节数组、字符串数组、资源数组和资源句柄已有转换。

实现按领域放在 `src/builtins/` 下的 `math.cpp`、`strings.cpp`、`io.cpp`、`fs.cpp`、`socket.cpp`、`process.cpp`。`registry.hpp` 定义注册接口，`registry.cpp` 实现注册与调用检查。`src/runtime/builtin_context.hpp` 和 `.cpp` 提供宿主服务，运行执行器、外部调用和宽整数也位于 `src/runtime/`。

## 简单函数：自动推导签名

在已有领域文件内编写实现，再在对应的 `register_*` 中注册：

```cpp
static double square(BuiltinContext&, double value) {
    return value * value;
}

// 空模块名表示全局可直接调用。
registry.scalar("", "square", &square, Effects::MayFail);
```

生成的语言签名为 `fn square(f64 arg0) f64;`。参数使用语言已有的转换规则匹配，返回浮点数通过统一入口检查有限性。实现不要直接操作 `VM`。

| C++ 类型 | Y1 类型 |
| --- | --- |
| `bool` | `bool` |
| `int8_t` 至 `int64_t`、相应无符号类型 | 对应位宽整数 |
| `float`、`double` | `f32`、`f64` |
| `char32_t` | `char` |
| `std::string` | `str`，通过 UTF-8 转换 |
| `std::u32string` | `str`，内容为 Unicode 标量 |
| `void` 返回 | 无返回值 |
| `std::tuple<A, B, ...>` 返回 | 多返回值，至少两个结果 |

字符串参数自动登记为 `const str`。宿主函数按值接收参数；需要修改调用者绑定时使用下面的显式接口。宽整数、数组和资源也使用显式接口。

## 复杂函数：显式 Y1 签名

```cpp
static BuiltinResults clear_text(BuiltinContext& ctx) {
    ctx.assign(0, ctx.utf8_string(""));
    return {};
}

registry.add("", "fn clear_text(str target);", &clear_text,
             Effects::MayFail | Effects::Allocate | Effects::MutateArgument);
```

`ctx.assign` 修改已绑定的实际参数；临时值和 `*value` 强制复制实参不会修改原变量。向只读参数写入或缺少修改权限会报错。

实现返回 `BuiltinResults`，每个元素是一个语言值。统一执行入口检查实参、返回值的数量和类型，并将宿主异常转换为带调用位置的语言错误。

## 系统模块

```cpp
registry.scalar("sys/example", "square", &square, Effects::MayFail);
```

构建会生成 `lib/sys/example.y1`，用户通过 `import sys/example; example.square(2.0);` 调用。系统模块身份来自选定系统库与注册表，实际声明的类型、参数只读属性和返回值必须与注册项一致。

已有领域增加函数只需实现和注册。新增领域时，再声明一个 `register_*` 并在 `Program::builtins()` 中调用，构建脚本会递归发现 `src` 下的 C++ 源码。

## 运行时服务与副作用

`BuiltinContext` 提供参数访问、类型查询、值构造、数值转换、可写绑定、随机状态和自动管理资源。`manage` 将资源登记到已有生命周期系统，资源释放继续遵循 Y1 的回收批次规则。

| 标志 | 含义 |
| --- | --- |
| `MayFail` | 可能产生运行时错误 |
| `Allocate` | 可能分配语言数据或资源 |
| `MutateArgument` | 接口允许修改复合参数 |
| `InputOutput` | 标准输入输出 |
| `FileSystem` | 文件或目录操作 |
| `Network` | 套接字操作 |
| `RandomState` | 访问随机数状态 |
| `Process` | 访问进程信息 |

这些标志目前用于描述和接口检查。原有部分系统函数的字符串形参是可写绑定，登记 `MutateArgument` 保留其既有声明；它不保证每次调用都发生修改。宿主 C++ 算术本身仍需正确实现语言的检查规则，自动签名适配不会重写 C++ 运算。

`cstr`、`class` 构造、`sizeof` 和数组 `append`/`pop` 涉及专门的编译期检查或类型规则，继续作为语言固有操作处理。

## 构建、生成与验证

```powershell
python tools/build.py
.\build\g0\yy42-g0.exe --list-builtins
python tools/sync_builtins.py build/g0/yy42-g0.exe --check
.\build\g0\builtin_registry_test.exe
python tools/test.py
python tools/test_repl.py
```

构建自动同步系统模块声明、[签名清单](../../../BUILTINS.md) 和 Vim 名称表；这些生成文件不手工维护。`--list-builtins` 输出 JSON，可供后续 Y1 编译器及工具读取。`--emit-builtin-modules DIRECTORY` 可单独生成一套系统模块声明。
