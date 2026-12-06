# g1：用 Y1 编写的解释器

g1 将目标程序作为 UTF-8 文本读取，使用本目录的词法器、语法分析器和值执行器处理。当前是引导阶段：g0 执行解释器本身的 Y1 源码，目标程序的解析和执行由 g1 完成。

## 构建与执行

```powershell
python tools/build.py
python tools/generate_g1_host.py
python tools/build_g1.py

# 执行文件；后面的参数传给目标 Y1 程序。
.\build\g1\yy42-g1.cmd examples\algorithms\classic\quick_sort.y1

# 无参数进入 REPL，也可以显式使用 repl。
.\build\g1\y1-g1.cmd
.\build\g1\y1-g1.cmd repl
```

`build/g1/` 保存独立的 Y1 源码、`generation.json` 和 `bootstrap/` 中固定的 g0 二进制、DLL、运行库；测试运行这份副本。`g1/y1-g1.cmd` 是直接运行工作区源码的开发入口。当前 `.cmd` 是引导启动器，原生 `yy42-g1.exe` 需要后续编译器阶段产生。

## 实现结构

| 文件 | 职责 |
| --- | --- |
| `main.y1` | 文件入口、参数、终端判断、REPL 输入 |
| `src/unicode.y1` | Unicode 字符分类范围与二分查找 |
| `src/tokens.y1`、`lexer.y1` | token、Unicode 名称、全角符号、排版引号、注释和转义 |
| `src/ast.y1`、`parser.y1` | AST、类型语法、Pratt 表达式及语句分析 |
| `src/value.y1` | 值、可写绑定、参数别名、复制、数组形状和转换 |
| `src/operators.y1` | 数值字面量、算术、比较与逻辑操作 |
| `src/runtime.y1` | 表达式执行、函数重载和递归、循环、多返回值、对象、方法、模块加载 |
| `src/host_support.y1` | 宿主参数匹配、数组视图与具体缓冲转换 |
| `src/host.y1` | 从统一注册表生成的 144 个宿主签名适配器 |

语言要求先定义后使用。执行器中的互相调用通过 `Engine` 的函数值字段连接；初始化在各实现定义之后完成，没有为引导增加前向声明规则。

源码使用当前 Y1 的 `const T[]`／`T[]` 数组输入接口，具体变量与返回值使用定长数组或 `T[*]`。函数值类型保留形参的 `const`，实例方法显式使用 `this` 访问接收者。生成的宿主适配器保留注册签名的只读约定，并为视图参数准备具体缓冲；生成文件从统一注册表更新。

目标程序的字面量支持数字中间下划线、显式整数后缀、十六进制浮点、直接舍入到 f32 的字面量，以及带标签、跨行和排版引号的原始字符串。`T[]` 形参可绑定同元素类型的定长数组、变长数组及视图，保持原存储；通过视图进行整块赋值时检查形状，通过视图不能改变长度。只读函数类型参数可写为 `fn(const i32[]) i32`。

宿主边界覆盖全局内建函数以及 `sys/fs`、`sys/socket`、`sys/process`。`std/fs`、`std/qbe` 等普通 Y1 模块由 g1 读取和解释。进程调用使用直接参数数组，目标程序可以自行拼接 QBE IL、执行 QBE、链接并运行生成的原生程序。

## 验证

```powershell
python tools/test_g1.py --all
python tools/test_g1_repl.py
python tools/test_native_pipeline.py --g1
python tools/generate_g1_host.py --check
```

交叉测试分别通过固定的 g0 和 g1 执行每个算法文件及 `g1/tests/programs` 中的正例、负例；检查各自的预期输出或诊断。报告保存在 `build/reports/g1-tests.json`，REPL 和 QBE 链路另存独立报告。Unicode 分类表通过 `tools/generate_g1_unicode.py` 从仓库中固定的 Unicode 数据生成。

验证包含 3 个前端单元程序、11 个目标程序正反例，以及 `--all` 加入的全部 173 个算法。当前 Linux 完整交叉验证为 **184/184**，包含全部算法；Windows 的 11 个目标程序对照及前端单元通过。REPL 测试包含数值后缀、十六进制浮点及多行原始字符串，共 12 项，Windows/Linux 均通过。报告分别记录宿主与 g1 的输出、错误、程序哈希和代际信息；独立单元结果保存在交叉测试报告的 `units` 字段。

双层解释的搜索算法较慢，测试默认每个程序允许 600 秒；可用 `--timeout` 调整，用 `--jobs` 指定并发数。`--all --retry-failed` 仅在解释器代际哈希、测试源码哈希均相同时重试失败项，并保留此前的失败记录。

创建命名快照：`python tools/generations.py g1-syntax-r1 --directory build/g1`，每次使用尚未占用的名称。快照包含 Y1 源码、固定宿主及其运行库、完整工作区源码归档与逐文件哈希，已有快照目录不会被覆盖。

## 当前边界

本版提供可执行的引导解释器，完整的 Y0/Y1 语义检查仍在开发。已有整数/浮点运算、字符串、数组、函数及函数值、重载、递归、流程控制、结构体、命名类、直接方法调用、源码模块和系统模块。REPL 支持持续变量和函数、多行括号／原始字符串／块注释输入、表达式显示、`:cancel`、`:reset`、`:quit`。

以下内容尚未达到完整语言规范：

- 独立的静态类型检查、控制流检查、整个函数名字空间检查，以及直接字段兼容的完整重载规则。
- `switch`、普通用户 `extern` 声明、`sizeof`、析构与用户指定资源释放函数的完整语义。
- `u256` 超过 `i256` 正数范围的值、循环对象的 g1 深比较、方法值及全部数组区域语法。
- 跨 REPL 输入单元的类型名字恢复、运行时错误后继续会话、事务回滚、`:type` 和 fmt。

未支持的语法会报告具体待实现项。当前对象存储和系统资源最终由引导宿主的回收系统承载；g1 的用户析构和完整生命周期规则需要单独实现和验证。QBE 示例证明的是工具链驱动能力，Y1 到 QBE 的完整编译器仍是后续工作。
