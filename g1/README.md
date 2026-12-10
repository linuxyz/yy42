# g1：Y1 解释器与 QBE 编译器

g1 用 Y1 编写，可以通过固定的 g0 宿主运行，也可以用 QBE 生成 native executable。`y1-g1` 解析并解释目标源文件。`y1-g1c` 按 module 生成 QBE IL，并调用 QBE、assembler 和 linker 生成 native executable。执行模型见 [架构说明](ARCHITECTURE.md)。

## 构建与运行

从仓库根目录执行：

```powershell
python tools/build.py
python tools/generate_g1_host.py
python tools/build_g1.py
build/g1/y1-g1.cmd examples/algorithms/classic/quick_sort.y1
build/g1/y1-g1.cmd
build/g1/y1-g1c.cmd --emit-il program.y1 -o build/program-il
```

Windows 入口为 `y1-g1.cmd`、`y1-g1c.cmd`；Linux 入口为 `y1-g1`、`y1-g1c`，构建命令使用 `python3`。`build/g1/` 包含 Y1 源码、代际清单及 `bootstrap/` 中固定的 g0、运行库和依赖。`g1/y1-g1.cmd`、`g1/y1-g1c.cmd` 直接运行工作区源码。

可以从指定的 g0 SDK 生成独立的 g1 目录，供交叉验证或并行运行。打包时使用复制后的宿主校验内建注册表和两个入口，代际清单记录该副本的哈希。

```powershell
python tools/build.py --build-dir build/g0-check
python tools/build_g1.py --host build/g0-check/y1-g0.exe --build-dir build/g1-check
python tools/test_g1.py --host build/g0-check/y1-g0.exe --build-dir build/g1-check --report build/reports/g1-check.json
```

解释器主文件后的参数传给目标程序。无参数或 `repl` 进入持久会话，支持多行输入、表达式显示、`:cancel`、`:reset`、`:quit`／`:q`。运行时错误会结束会话。

生成本机程序需要 QBE、C 工具链和对应平台的公共运行库。例如 Windows：

```powershell
python tools/build_qbe.py
build/g1/y1-g1c.cmd --native program.y1 -o build/program.exe --qbe build/tools/qbe-1.3/qbe.exe --cc C:/DevHome/.tools/llvm-mingw/bin/clang.exe --target amd64_win --runtime-lib build/g0/liby1_runtime.a
```

`build_qbe.py` 读取并校验本地 `.tools/qbe-1.3.tar.xz`。Linux x64 使用目标 `amd64_sysv`，Linux arm64 使用 `arm64`，并指定对应平台的 QBE、`cc` 和 `liby1_runtime.a`。编译器选项按示例顺序传入；输出目录、执行文件及本机编译中间目录 `EXE.g1-build/` 必须不存在。

`--native` 默认同时处理最多 4 个 module 的 object files。可在参数末尾用 `--jobs N` 指定 1–64 个任务槽，例如 `--jobs 1` 串行构建。每份 IL 就绪后可提交给 QBE，随后汇编。所有任务成功后按 `modules.txt` 的顺序链接。工具输出保存在各 module 的 `.qbe.stdout`、`.qbe.stderr`、`.cc.stdout` 和 `.cc.stderr` 中。工具失败时保留 `.partial` 目录。

## g1c 自举验证

```powershell
python tools/bootstrap_g1c.py --interpreter
```

脚本先让 g0 托管的 g1c 将 `g1/compiler_main.y1` 编成 `y1-g1c-stage1`，再用该原生编译器生成 `y1-g1c-stage2`。每代先生成模块 IL，等编译器进程退出后再运行 QBE、汇编器和链接器。两代分别保留可执行文件和模块 IL。验证逐模块比较 IL 哈希，并记录阶段、命令、退出状态和日志。构建目录默认为 `build/g1-self-host/`，每次运行创建独立子目录。

可用 `--seed PATH` 指定已有的原生 g1c。脚本先用它构建所选源码，再用该产物生成待比较的两代原生编译器。编译器的 `--list-units INPUT` 从顶层导入建立依赖图，并列出依赖顺序中的模块 IL 路径。使用 `--emit-il INPUT -o DIRECTORY --unit FILE` 可以生成列表中的一个模块。命令读取所需的模块声明，输出包含该模块和公共入口文件。

`--interpreter` 让 Stage 2 编译器继续构建 `y1-g1-stage2`，并用 REPL 验证 native interpreter。`--bin-dir` 将通过验证的两个原生产物以 `y1-g1c` 和 `y1-g1` 的名称复制到指定目录。

## 支持范围

| 入口 | 实现范围 |
| --- | --- |
| 解释器 | 整数／浮点／字符串、数组、函数及函数值、重载、递归、循环与 switch、结构体、命名类、方法、源码模块、位置返回、sizeof 布局查询、函数与模块参数 token；全局内建与 `sys/fs`、`sys/socket`、`sys/process` 宿主服务 |
| QBE 编译器 | 8 至 256 位整数、bool／char／f32／f64、字符串、一／二维定长数组、一维变长数组及整数组视图形参、普通标量多返回值、全局标量位置返回、可静态解析的函数重载、全局函数值及间接调用、分支、三子句循环、一维数组和字符串遍历、源码模块、部分类型化内建和程序参数 |

解释器使用 AST 和 typed register plan。计划的 scalar lanes 覆盖 8–256 位整数、bool、f32、f64、char、str 和资源引用。数组下标、多维子区域、`for ref`、record field 和函数值共享位置访问规则。数值及文本字段在计划执行期间使用对应的 raw lane。struct 和数组保留值复制语义，class 和函数值传递已有引用或 handle。计划外的表达式和调用由通用 evaluator 执行。QBE 输出使用目标原始类型、数组描述符及类型化运行库调用。

g1 和 g1c 先建立顶层源码导入图，再按依赖顺序检查模块。g1c 按相同顺序生成 IL，后续模块通过导入绑定读取该模块的导出声明。导入文件的顶层带花括号函数先收集签名并记录函数体范围，再沿调用、函数值和全局初始化中的引用展开所需的函数体。同名重载一起展开。模块顶层语句、类型与方法继续完整处理。出现嵌套导入时，g1 保守地展开已发现的函数体。模块初始化在执行到 `import` 时发生，同一模块初始化一次。

解释器记录能够静态解析的调用和直接字段。参数按逐项匹配质量比较，再比较缺省数量。已知的初始化、赋值和返回目标参与结果重载选择。函数值绑定检查参数类型、结果和只读约定，间接调用按函数值声明的契约检查实参。位置检查覆盖可静态识别的只读目标和局部逃逸，运行时复核实际存储。其他检查包括常量数组维度、`sizeof`、case 常量和控制流。完整静态类型与确定初始化、复杂调用上下文中的重载、用户 `extern`、析构、资源释放和部分数组区域语法仍有缺口。u256 高半区及循环对象深比较也有实现限制。

QBE backend 使用 raw QBE types 处理标量。128 与 256 位整数通过专用 runtime 运算，由 runtime context 持有。位置返回支持全局标量和位置结果转发。数组元素支持基础类型、字符串、不透明资源、命名 class 引用及 inline struct。一维变长数组支持 `append` 和 `pop`，二维矩形数组支持查询各轴长度和元素总数。struct lowering 支持跨 module 的类型名和 literal、局部及全局变量、字段访问、数组元素、值复制和逐字段 equality。struct 的 class 字段随值复制和销毁更新 reference count。

命名 class 支持跨 module 构造、嵌套 class、字段访问、递归字段 equality 和直接方法调用。字段可保存标量、字符串、数组、class 引用和全局函数值。直接调用可读取声明 module 中的默认实参。默认 C 库的 `extern` 支持标量和匿名 `class` 指针形参，以及 void 或单标量结果，可用 `cstr` 传 C 字符串。struct 参数与返回值、struct 方法、嵌套 inline aggregate、方法位置返回、按结果类型区分的方法重载、绑定方法值、数组 slice 与数组元素位置返回仍有缺口。

module 导入在顶层声明，`std/` 从标准库目录解析源码，并接受 `sys/fs`、`sys/process`、`sys/socket` 的系统 module 声明。native runtime 通过 typed ABI 调用文件、目录、socket、process 及终端接口，byte I/O 使用连续的 `u8` 数组。native string descriptor 使用 UTF-8 数据，`str.len` 计算 UTF-16 code units。在 module 顶层，`$0` 为编译时入口的绝对源码路径。在函数内，`$n` 读取形参的当前值。LLVM backend 未实现。

## 源码与验证

`main.y1` 是解释器入口，`src/` 包含词法器、语法分析器、值模型和执行器；`compiler_main.y1` 是编译器入口，`compiler/` 包含模块图、内建适配及 QBE 输出。内建接口由 `g0/builtins/table.def` 生成。

```powershell
python tools/test_g1.py --all
python tools/test_g1_repl.py
python tools/test_g1_scalar_state.py
python tools/test_native_pipeline.py --g1
python tools/generate_g1_host.py --check
python tools/generate_g1_builtins.py --check
python tools/test_g1_compiler.py
python tools/test_g1_benchmarks.py
```

交叉测试通过固定宿主分别运行 g0、g1，检查输出及诊断，并记录源码、宿主哈希和代际信息。报告位于 `build/reports/`；测试覆盖与通过数量以本次报告为准。测量方法见 [性能验证](PERFORMANCE.md)。

`tools/test_native_pipeline.py --g1` 同样支持使用 `--binary` 和 `--build-dir` 选择宿主与打包目录。QBE 可通过 `--qbe` 指定，缺省依次检查项目构建目录和 PATH。C 工具链按 `--cc`、`CC`、所选 SDK 的 `compiler.path`、PATH 的顺序选择。报告记录实际工具和目标平台。
