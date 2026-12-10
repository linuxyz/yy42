# YY42

YY42 is Yet Your final Answer — YY42 Programming Language.

Y0 定义类型、表达式、数组、类、函数和控制流，源文件后缀为 `.y0`。Y1 在此基础上提供脚本装载、模块、资源管理、解释器服务和 C ABI，源文件后缀为 `.y1`。语言定义见 [NFR-Y0.md](NFR-Y0.md)、[NFR-Y1.md](NFR-Y1.md)，紧凑编码约定见 [AGENTS-y1.md](AGENTS-y1.md)。

各代入口、backend、runtime 和自举路径见 [Y1 工具链总览](docs/TOOLCHAIN-OVERVIEW.md)。

## 构建和执行

默认从 `g0/` 构建 C11 编写的解释器 `y1-g0`、Y1 → C11 编译器 `y1-g0c` 及运行库 SDK，支持 Windows x86-64 和 Linux x86-64。Windows 默认使用 LLVM-MinGW；`--toolchain w64devkit` 使用 `C:\Apps\w64devkit` 的 GCC，并将产物放到独立目录。详细选项见 [构建说明](docs/BUILDING.md)。

```powershell
python tools/build.py
build/g0/y1-g0.exe examples/language/array_views.y1
build/g0/y1-g0.exe --check examples/language/literals.y1
build/g0/y1-g0.exe examples/algorithms/classic/quick_sort.y1
build/g0/y1-g0c.exe -O2 examples/algorithms/classic/quick_sort.y1 -o build/quick.exe
build/quick.exe
```

无参数启动或执行 `repl` 进入持久会话，支持多行输入、表达式展示、`:help`、`:type EXPR`、`:cancel`、`:reset` 和 `:quit`。

```powershell
build/g0/y1-g0.exe
build/g0/y1-g0.exe repl
```

CMake 只编译 C。以下配置使用 LLVM-MinGW 的 make 工具：

```powershell
cmake -S . -B build/cmake-g0-c11 -G "MinGW Makefiles" -DCMAKE_C_COMPILER=C:/DevHome/.tools/llvm-mingw/bin/clang.exe -DCMAKE_MAKE_PROGRAM=C:/DevHome/.tools/llvm-mingw/bin/mingw32-make.exe -DCMAKE_BUILD_TYPE=Release
cmake --build build/cmake-g0-c11 --parallel 2
ctest --test-dir build/cmake-g0-c11 --output-on-failure
```

## 源码与接口

实现结构及运行文件见 [g0 README](g0/README.md) 与 [实现说明](docs/IMPLEMENTATION.md)。`y1_core` 包含解释器；独立的 `y1_runtime` 提供静态库和动态库，默认静态链接。内建函数的 ID、模块、Y1 签名、运行符号、适配方式和副作用集中在 `g0/builtins/table.def`。公共接口与扩展共享方式见 [公共运行库](docs/RUNTIME.md)。

`y1-g0x` 复用 g0 frontend 和 C11 emitter，通过 TinyCC 在内存执行 Y1 或生成 native executable。构建方式和运行命令见 [g0x](g0x/README.md)。

- [增加内建函数](docs/ADDING_BUILTINS.md)
- [已注册签名](docs/BUILTINS.md)
- [Y1 → C11 编译器与优化模式](docs/C11-COMPILER.md)
- [C11 语义验证](docs/C11-REVIEW.md)
- [示例说明](examples/README.md)
- [边界测试说明](tests/corners/README.md)

```powershell
build/g0/y1-g0.exe --list-builtins
python tools/sync_builtins.py build/g0/y1-g0.exe --check
```

参考实现、开发记录与阶段测量集中在 [参考目录](docs/reference/README.md)。

## 验证

```powershell
python tools/test.py
python tools/test_corners.py
python tools/test_integer.py
python tools/test_runtime.py
python tools/test_repl.py
python tools/test_process.py
python tools/test_source_encoding.py
python tools/test_compiler_modes.py
python tools/test_compiler.py --modes 0 1 2 x
build/g0/builtin_registry_test.exe
```

`examples/algorithms/` 包含 173 个独立算法，`examples/language/` 展示当前语言的类型与接口用法。两组示例都参加正常回归。测试失败返回非零，报告写入 `build/reports/`。

## 代际文件

当前支持 Y0 与 Y1 的解释器命名为 `y1-g0`：`y1` 表示支持的语言层级，`g0` 表示实现代际；Windows 加 `.exe`。当前默认产物是 `build/g0/y1-g0.exe`。每代的源码、执行文件、运行库和验证报告分别保存，已有命名快照不覆盖。

```powershell
python tools/generations.py my-g0-build --binary build/g0/y1-g0.exe
```

g1 用 Y1 编写，可以通过 g0 host 运行，也可以原生自举。`y1-g1` 提供解释器，`y1-g1c` 按 module 输出 QBE `.il`，并可并行调用 QBE 和 assembler 生成 object files，再链接为 executable。构建、用法与支持范围见 [g1 README](g1/README.md)，执行模型见 [架构说明](g1/ARCHITECTURE.md)。

`build/g0/generation.json` 记录实现语言、执行文件及源码哈希。`g1/` 保存 Y1 编写的引导解释器，使用独立目录和固定的宿主文件。

## Vim 高亮

语法文件位于 [editors/vim/syntax/y1.vim](editors/vim/syntax/y1.vim)，支持 `.y0` 和 `.y1`。安装说明见 [editors/vim/README.md](editors/vim/README.md)。

编辑器可通过 `y1-lsp` 获得实时诊断。构建、启动与未保存文件的检查行为见 [Y1 语言服务器](docs/LSP.md)。
