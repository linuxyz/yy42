# Y1 编译工具链基础能力审查

本轮目标：用 Y1 程序生成 QBE IL，调用 QBE 和本机 C 工具链，生成并运行 native 可执行文件。g0 的语言执行方式仍为解释执行，编译器的语义分析和 IL lowering 属于后续开发。

## 已整理的源码边界

| 目录或文件 | 职责 |
| --- | --- |
| `src/builtins/registry.hpp`、`registry.cpp` | 统一签名、效果、处理函数注册和调用检查 |
| `src/builtins/math.cpp`、`strings.cpp`、`io.cpp` | 全局宿主函数 |
| `src/builtins/fs.cpp`、`socket.cpp`、`process.cpp` | 系统模块接口 |
| `src/runtime/builtin_context.hpp`、`.cpp` | 宿主函数可访问的运行时服务 |
| `src/runtime/vm.cpp`、`native.cpp`、`integer.hpp` | 解释执行、外部 ABI、宽整数 |
| `src/runtime/process.hpp`、`.cpp` | 原生进程和管道实现 |
| `src/frontend.cpp`、`sema.cpp` | 现有 g0 词法、语法和类型检查 |
| `lib/std/fs.y1`、`qbe.y1` | 用 Y1 实现的文本文件和 QBE 驱动 |

## 能力审查与落地

| 能力 | 审查结果与处理 |
| --- | --- |
| IL 文本生成 | 已有字符串、数组和 `sprintf`；新增 `join`，便于按行积累后一次拼接 |
| 文本与字节文件 | 已有二进制文件接口；用 Y1 实现 `std/fs.read_text`、`write_text` |
| 常量路径传参 | 原有部分只读字符串接口声明为可写；文件和 socket 的只读字符串参数统一为 `const str` |
| 路径处理 | 新增 `absolute`、`canonical`、`join`、`parent`、`filename`、`extension`、`is_absolute` |
| 工具启动与退出状态 | 新增 `sys/process.run`，以参数数组启动程序并等待完成 |
| 标准流 | 并行写入 stdin、读取 stdout/stderr，覆盖超过管道缓冲区的双向数据测试 |
| 二进制诊断或输出 | `run_bytes` 保留原始字节；文本版 `run` 严格按 UTF-8 解码 |
| 工具定位 | 支持从 PATH 启动程序、显式工具路径及 `process.env` 读取环境 |
| Y1 命令行入口 | `process.args()` 返回脚本参数，`is_terminal(0/1/2)` 判断标准流是否为终端 |
| Unicode 与引号 | Windows 使用宽字符进程 API，逐个转义实参，覆盖空参数、空格、引号、尾随反斜杠和中文 |
| QBE 驱动 | `std/qbe.emit_assembly` 和 `build_native` 用 Y1 实现，并保留 IL 与汇编供复核 |
| 注册信息重复维护 | 全局函数与系统函数共用注册表，自动生成 `.y1` 声明、签名清单和 Vim 名称表 |

## QBE 调用边界

核查的上游版本为 QBE 1.3，支持 `amd64_win`。发行包以 `qbe` 工具为入口；`main.c` 与 `parse.c` 存在直接 `exit`，且编译过程使用全局状态。当前采用独立进程边界，通过 Y1 的 `std/qbe` 库调用。进程内库接入需要另行设计可恢复错误、状态重置与 C ABI 包装。

IL 通过 stdin 交给 QBE，汇编从 stdout 捕获，再由 Y1 文件接口写入目标文件。这样文件存取与 Unicode 路径处理集中在已有的 Y1 运行时。工具失败的退出状态和诊断返回给调用者，解释器会话仍可继续。

## 可重复验证

```powershell
# 官方源码包下载到 .tools/qbe-1.3.tar.xz 后，构建脚本校验其 SHA-256。
python tools/build_qbe.py
python tools/build.py
python tools/test_process.py
python tools/test_native_pipeline.py
```

`examples/compiler/qbe_native.y1` 自行拼接 IL，调用 `std/qbe`，将原生程序链接到包含空格和中文的路径，再运行该程序并验证退出状态为 42；随后提交错误 IL，验证 QBE 错误能被捕获。测试使用真实 QBE 1.3 和 Clang。

目前实测平台为 Windows x86-64。进程实现包含 POSIX 分支，尚需在对应平台执行同一套测试。首版进程 API 使用完整缓冲和同步等待，受可用内存约束；超时取消、异步任务和可配置环境覆盖可在实际开发需要时增加。

## 后续 g1

按当前决定，先开发用 Y1 编写的 g1 解释器，g0 作为引导运行环境和语义对照。共享词法、语法及类型表示稳定后，再推进 g1c 编译器。新语言实现与宿主运行时分开维护，不用“调用 g0 执行目标源码”的包装冒充 g1 解释逻辑。

g1 源码已放在 `g1/`。它将目标源文件作为文本读入，自行词法分析、语法分析和解释执行；宿主函数适配器从 g0 注册表生成。已能通过源码模块加载执行 `examples/compiler/qbe_native.y1`，完成同一条 QBE 原生链路。使用 `python tools/build_g1.py` 固定引导程序及 Y1 源码，再用 `python tools/test_native_pipeline.py --g1` 重复验证。g1 的实现边界和后续工作记录在 `g1/README.md`。

参考：[QBE 1.3 发布说明](https://c9x.me/compile/release/qbe-1.3.html)、[QBE IL](https://c9x.me/compile/doc/il.html)、[Windows 管道重定向](https://learn.microsoft.com/en-us/windows/win32/procthread/creating-a-child-process-with-redirected-input-and-output)。下载源码的校验值及许可保存在本机 `build/tools/qbe-1.3/`。
