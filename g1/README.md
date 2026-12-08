# g1：Y1 解释器与 QBE 编译器

g1 用 Y1 编写，通过固定的 g0 宿主运行。`y1-g1` 解析并解释目标源文件；`y1-g1c` 按模块生成 QBE IL，并可调用 QBE、汇编器和链接器生成本机程序。解释器与编译器的支持范围不同，具体执行模型见 [架构说明](ARCHITECTURE.md)。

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

`build_qbe.py` 读取并校验本地 `.tools/qbe-1.3.tar.xz`。Linux 将目标改为 `amd64_sysv`，指定 Linux 的 QBE、`cc` 和 `liby1_runtime.a`。编译器选项按示例顺序传入；输出目录、执行文件及本机编译中间目录 `EXE.g1-build/` 必须不存在。

## 支持范围

| 入口 | 实现范围 |
| --- | --- |
| 解释器 | 整数／浮点／字符串、数组、函数及函数值、重载、递归、循环与 switch、结构体、命名类、方法、源码模块、位置返回、sizeof 布局查询、函数与模块参数 token；全局内建与 `sys/fs`、`sys/socket`、`sys/process` 宿主服务 |
| QBE 编译器 | i32／bool／f32／f64、字符串、一／二维定长数组、一维变长数组及整数组视图形参、普通标量多返回值、全局标量位置返回、可静态解析的函数重载、分支与循环、源码模块、部分类型化内建和程序参数 |

解释器使用 `Value`、`Cell`、`Place` 和 AST，并为符合条件的 i32／bool 及一维 i32 数组循环准备寄存器计划。QBE 输出使用目标原始类型、数组描述符及类型化运行库调用。

解释器在执行文件之前准备顶层源码导入图，检查各模块并记录能够静态解析的调用和直接字段。参数按逐项匹配质量比较，再比较缺省数量。已知的初始化、赋值和返回目标参与结果重载选择。函数值绑定检查参数类型、结果和只读约定，间接调用按函数值声明的契约检查实参。位置检查覆盖可静态识别的只读目标和局部逃逸，运行时复核实际存储。其他检查包括常量数组维度、`sizeof`、case 常量和控制流。完整静态类型与确定初始化、复杂调用上下文中的重载、用户 `extern`、析构、资源释放和部分数组区域语法仍有缺口。u256 高半区及循环对象深比较也有实现限制。

QBE 编译器复用语义准备和参数匹配，对支持的类型生成原始 QBE 操作。位置返回支持全局标量和位置结果转发。一维变长数组支持 `append`。类、结构体、函数值、缺省实参、`pop`、数组 slice 与数组元素位置返回尚无生成路径。整数算术以 i32 为限，i64 用于部分转换边界。模块导入支持源码模块与 `sys/process`，在模块顶层声明。临时数组和字符串由运行上下文统一回收。LLVM 后端未实现。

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
