# Y1 工具链总览

Y1 工具链有五个入口，运行 Y0/Y1 源码或生成 C11、QBE IL 和 native executable。名称中的 `y1` 表示语言层级，`g0` 和 `g1` 表示实现代际，`c` 表示 compiler，`x` 表示 TinyCC 执行入口。构建和自举已在 Windows x86-64 与 Linux x86-64 验证。

## 入口与依赖

| 入口 | 实现 | 用途 | 构建与运行依赖 |
| --- | --- | --- | --- |
| `y1-g0` | C11 | 解释执行、`--check`、REPL | C11 toolchain 构建 g0 SDK。运行使用公共 runtime，默认静态链接 |
| `y1-g0c` | C11，与 g0 共用 frontend | `--emit-c` 输出逐 module 的 C11 和 header，也可生成 native executable | GCC 或 Clang、公共 runtime。managed lowering 还使用 `liby1_native.a` |
| `y1-g0x` | C11，复用 g0 frontend 和 C11 emitter | 用 TinyCC 在内存执行 Y1，或用 `--native` 生成 executable。可构建 g1c seed | g0 SDK、TinyCC SDK。直编产物随附 g0x support library 及所需 FFI 依赖 |
| `y1-g1` | Y1 | 解释执行、REPL。支持函数级 typed VM、循环执行计划和通用 AST evaluator | 可通过 g0 host 启动，也可由 g1c 编译成原生 executable |
| `y1-g1c` | Y1，与 g1 共用 frontend | `--emit-il` 输出逐 module 的 QBE IL，`--native` 生成 executable | 可通过 g0 host 启动，也可原生自举。native 构建需要 QBE、assembler、linker 和目标平台的 `liby1_runtime.a` |

默认 SDK 位于 `build/g0/`，g0x 位于 `build/g0x/`，g1 托管包位于 `build/g1/`。Windows 的 g0 入口使用 `.exe`，g1 托管入口使用 `.cmd`。Linux 使用无后缀入口。原生 g1 与 g1c 的输出位置由构建命令指定。 [构建说明](BUILDING.md) · [TinyCC 入口](../g0x/README.md) · [g1 用法](../g1/README.md)

## 共用结构

- **Frontend 和执行。** 源码先经 lexer、parser 和语义准备形成 AST。两个解释器都有面向部分数值表达式或循环的执行计划。g0 的通用路径使用 `YValue`，g1 的通用路径使用 Y1 定义的值和位置对象。Y0 的按值遍历和 `for (ref v : array)` 均接入解释和 native 路径。位置借用支持值类型、struct 和 class 数组，`const` 来源产生只读绑定。
- **Module。** 两条 compiler 路径按源 module 输出独立文件，并保留经过转义的逻辑路径。C11 使用 header 和链接符号，QBE 使用跨 module 符号。独立入口调用主文件的 module initializer。程序执行到 `import` 时初始化被导入的 module，每个 module 初始化一次。
- **Runtime。** `liby1_core.a` 提供 g0 host，`liby1_native.a` 提供 managed C11 AOT 的语言对象和位置支持，`liby1_runtime.a` 及 DLL/SO 提供公共 typed runtime 和系统服务。内建签名统一来自 `g0/builtins/table.def`，驱动 C adapter、g1 host adapter、QBE builtin contracts 和签名文档。 [公共运行库](RUNTIME.md) · [内建签名](BUILTINS.md)

## Native backend

| 路径 | 输出与执行模型 |
| --- | --- |
| C11 | 按 module 生成 `.c/.h`，独立生成 `_main.c`。支持 direct lowering 的程序使用 typed C storage 和函数签名，其余使用 managed AOT。生成的 C 保留 `#line`。native 构建提供 `-O0/-O1/-O2/-Ox` |
| TinyCC | 使用相同的 C11 emitter，逐 module 交给 `libtcc`，支持内存重定位执行及 native 输出 |
| QBE | 使用 raw QBE scalar、typed descriptor 和公共 runtime。覆盖整型、浮点、字符串、函数值、命名 class、inline struct 以及一维和二维数组的已实现用法。LLVM backend 尚未实现 |

g1c 按依赖顺序做 frontend 检查和 IL lowering。每份 IL 写完后即可提交 QBE 和 assembler，`--native` 默认 4 个任务槽，`--jobs 1` 可串行运行，最大 64。Driver 按 `modules.txt` 的顺序链接。工具失败时保留 `.partial` 和分 module 的 stdout/stderr。逐 module frontend worker 需要可独立读取的 module interface，目前由同一个 compiler 进程执行。 [C11 backend](C11-COMPILER.md) · [QBE 架构](../g1/ARCHITECTURE.md)

## 自举与验证

| 阶段 | 产物 | 构建方式 |
| --- | --- | --- |
| Stage0 | g0 SDK、g0x | C11 toolchain 构建 SDK，g0x 另用 TinyCC SDK |
| Stage1 | s1-g1c | g0x 将 Y1 编写的 g1c 生成为 TinyCC native executable |
| Stage2 | 原生 g1c、原生 g1 | g1c 生成 QBE IL，再经 assembler 和 linker 生成 executable |

也可用 g0 或 g0x 直接托管 Y1 写的 g1c，取得第一份 QBE-native g1c。已有可信 native g1c 时，可用它重编自身和 g1。Windows、Linux 的自举各复现了 17 份字节一致的 compiler IL。串行与并行构建分别验证了 18 组一致的 interpreter IL、汇编和 object file，原生 interpreter 通过 REPL 测试。

当前原生 g1c 由编译时 `$0` 定位 `runtime.il` 和标准库。可搬迁的 toolchain package、Y1 源码 formatter，以及公共 runtime 中语言逻辑的逐步迁移，属于完整工具链自举的后续工作。QBE、assembler、linker 和 OS/FFI adapter 可以保留。 [自举命令](../g1/README.md#g1c-自举验证)

| 验证范围 | 命令 |
| --- | --- |
| g0 语言与边界行为 | `python tools/test.py`、`python tools/test_corners.py` |
| g0 与 C11 native | `python tools/test_compiler.py --all --corners --modes 0 1 2` |
| TinyCC 入口 | `python tools/test_g0x.py` |
| g0 与 g1 interpreter | `python tools/test_g1.py --all` |
| QBE module、runtime 和并行 driver | `python tools/test_g1_compiler.py` |
| 原生 g1c 自举和 g1 REPL | `python tools/bootstrap_g1c.py --interpreter` |

## 开发辅助

`y1-g0` 和 `y1-g1` 无参数时进入 REPL。`y1-lsp` 复用 g0 frontend 为编辑器提供实时诊断，仓库提供 VS Code 和 Neovim 配置以及 Vim syntax。GitHub Actions 的 `toolchain` 工作流在 Windows amd64、Linux x64 和 Linux arm64 上构建 g0 SDK 以及 g0 托管的 g1 和 g1c。Windows amd64 和 Linux x64 还构建并验证 g0x、原生 g1 和原生 g1c。 [构建矩阵](BUILDING.md#产物与测试) · [语言服务器](LSP.md) · [诊断编号](DIAGNOSTICS.md) · [性能验证](../g1/PERFORMANCE.md)

语言规则见 [NFR-Y0](../NFR-Y0.md)、[NFR-Y1](../NFR-Y1.md) 和 [AGENTS-y1](../AGENTS-y1.md)。各入口的详细支持范围见对应 README。
