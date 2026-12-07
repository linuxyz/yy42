# yy42-g0 的文件大小与 DLL 依赖

分析对象：Windows x86-64、LLVM-MinGW clang++ 23.1.5 构建的 `build/g0/yy42-g0.exe`。所有数字均为实测字节数。实验文件位于 `build/size-study/`，正式执行文件及代际快照未改动。

## 大小来自哪里

| 项目 | 字节数 | 含义 |
| --- | ---: | --- |
| 完整执行文件 | 15,448,064 | 当前 Python 构建脚本产物 |
| `.debug_*` 段合计 | 14,407,168 | 占文件约 93.3%，用于调试 |
| `.text` 有效内容 | 567,862 | 实际机器代码，段在文件中占 568,320 字节 |
| `.rdata` 有效内容 | 241,064 | 常量、只读数据等 |
| COFF 符号记录 | 44,640 | 另有 159,180 字节符号字符串表 |

`tools/build.py` 对普通构建使用 `-O1 -g`，对 `--debug` 使用 `-O0 -g`。两条路径都保留完整调试信息，链接后也不执行 strip。默认构建具有调试用途，不能把它的文件大小直接视为发行体积。

最大的调试段包括 `.debug_str`、`.debug_info`、`.debug_loc`。C++ 模板、标准库类型、局部变量和源码位置都会产生调试记录；这些记录远大于本项目的机器代码。调试段的文件字节数也不能直接当成程序运行时的常驻内存。

解释器内包含前端、类型检查、VM、REPL、fmt 和内建函数实现；生成 native 程序时调用外部工具。执行文件没有嵌入 LLVM 或 QBE 编译后端。

PE 中还记录了 64 MiB 栈保留量、4 KiB 初始提交量。这是进程虚拟地址空间的栈设置，不是执行文件中填充了 64 MiB，也不是启动即占用 64 MiB 物理内存。

## 同一实现的隔离实验

| 产物 | 字节数 | 操作 |
| --- | ---: | --- |
| 当前 g0 | 15,448,064 | `-O1 -g`，动态 C++ 运行库 |
| strip-debug | 1,040,384 | 只删除调试信息 |
| strip-all | 836,608 | 删除调试与符号信息 |
| 静态 C++ 运行库 | 1,661,440 | 同一组目标文件，以 `-static -Wl,-s` 重新链接 |
| 已有 CMake Release | 1,108,992 | 独立构建配置，仅作为参考 |

前两种 strip 操作没有重编译源程序。静态运行库实验保留 C++ 异常和现有语言功能，仅改变链接与符号处理。静态运行库增大单个 exe，但减少发行目录所需 DLL 的总大小。CMake Release 的编译优化配置不同，不适合用来单独衡量某一个链接选项的收益。

隔离动态包使用 strip-all 的 exe、去符号的 libc++/libunwind、同一 LLVM-MinGW 工具链的 libffi。隔离静态包只保留静态运行库 exe 和该 libffi；两个目录都包含标准模块，测试时额外放入 C ABI 测试夹具 DLL。子进程 PATH 只保留 Windows 与 System32，排除开发工具目录提供依赖的可能。

- 静态包：251/251 现有用例通过。
- 动态包：首次 250/251，通过之外的一项为文件 I/O 用例 20 秒超时；该用例单独复测 1/1 通过。保留两份报告，不将首次结果写成全部通过。
- 不带任何第三方 DLL 的静态核心包：普通语言程序通过；执行普通 C `extern` 调用时，按预期报告 libffi 不可用。

报告：`build/reports/size-static-tests.json`、`size-dynamic-tests.json`、`size-dynamic-file-retest.json`、`size-no-ffi.json`。这些回归结果验证打包实验没有暴露功能差异，不表示其他语言边界已经全部实现；语法语义边界由 `corner-tests.json` 独立报告。

## 哪些 DLL 是必需的

| DLL | 当前文件字节数 | 作用与部署判断 |
| --- | ---: | --- |
| `libc++.dll` | 2,000,384 | C++ 标准库；当前动态运行库构建需要 |
| `libunwind.dll` | 183,808 | 异常展开支持；当前 exe 及 libc++ 的导入依赖 |
| `libwinpthread-1.dll` | 317,440 | 当前 exe、libc++、libunwind 的导入链均不需要它；隔离包未携带且已通过相应用例 |
| `libffi-8.dll` | 28,160 | 当前从 Python 目录复制的 C ABI 调用库，由程序动态加载 |
| `y1_native_fixture.dll` | 45,056 | C ABI 回归测试夹具，不是产品运行库 |

当前 exe 的第三方直接导入为 libc++ 和 libunwind。KERNEL32、SHELL32、WS2_32 和 `api-ms-win-crt-*` 属于 Windows 系统接口/CRT，不能把它们都当成需随程序附带的第三方文件。静态实验的导入表只剩这些系统依赖，因此这里的“静态”仍然依赖 Windows 系统库。

libffi 不在 exe 的静态导入表里：`src/runtime/native.cpp` 用 `LoadLibrary` 加载。未找到它时解释器仍能处理普通程序，到链接普通 C 外部函数时才报错。系统内建函数使用宿主注册接口，不等于每次调用都经过 libffi。需要普通 C ABI 的用法和自举入口中的相应外部调用，仍需提供 libffi。

构建脚本目前无条件尝试复制 libc++、libunwind、winpthread；`-pthread` 编译选项本身不能证明当前产物依赖 winpthread。应根据实际导入链和隔离运行结果选择发行文件。

还有一个可消除的依赖来源：从 Python 复制的 libffi 导入 `VCRUNTIME140.dll`；本机 LLVM-MinGW 自带的 libffi 只导入 Windows 系统库。隔离实验使用后者，并通过包含 C ABI 结构体传递等测试的现有用例集。它原大小 64,512 字节，strip-all 后 26,112 字节。选择相同工具链的 libffi 可以避免为这一个库额外要求 MSVC 运行时；更换工具链后仍需核对 ABI 和执行回归。

## 发行大小及建议

以本次实际文件为准，只累计 exe 与第三方运行库，不包含标准模块源码、文档、测试夹具：

| 组合 | 总字节数 |
| --- | ---: |
| 当前 exe + 当前复制的四个 DLL | 17,977,856 |
| 精简动态包：exe + libc++ + libunwind + 工具链 libffi | 2,607,104 |
| 静态 C++ 运行库包：exe + 工具链 libffi | 1,687,552 |
| 静态核心 exe，不提供 C ABI 外部调用 | 1,661,440 |

适合后续落实的构建组织：保留有符号的开发构建；增加独立发行目录，将调试信息单独保存；发行构建使用无调试信息或独立调试文件，按需去除符号。Windows 便携包可优先采用本次验证过的静态 C++ 运行库方案，再附带同工具链 libffi 及 `lib/` 模块。共享运行库有复用需求时，精简动态包同样合理。

构建目录里的 `.o`、链接 map、integer driver、注册表测试 exe、测试夹具和其他辅助产物不应整体复制为发行包。当前主要问题是调试与发行产物、运行依赖与测试依赖尚未分别打包；体积测量没有给出将 C++17 重写为 C11 的理由。

## 复核方法

```powershell
python tools/analyze_pe.py build/g0/yy42-g0.exe build/g0/libc++.dll build/g0/libunwind.dll
python tools/analyze_pe.py build/size-study/g0-strip-all.exe build/size-study/g0-static-runtime.exe
```

`tools/analyze_pe.py` 只用 Python 标准库读取 PE 段、符号表大小、栈设置和直接导入，输出 SHA-256 以明确分析对象。汇总原始数据保存在 `build/reports/pe-size-study.json`。动态加载依赖需结合源码检查，不能只看直接导入表。

去除符号时可在副本上使用 `llvm-strip --strip-debug` 或 `--strip-all`；两者删除内容不同，详见 [LLVM llvm-strip 文档](https://www.llvm.org/docs/CommandGuide/llvm-strip.html)。静态链接实验的完整参数保存在 `build/size-study/static-link-command.json`：使用 `src/` 当前源文件对应的目标文件，加 `-static -Wl,--stack,67108864 -Wl,-s -lws2_32 -lshell32`；不要用可能包含辅助程序或残留文件的整个构建目录目标文件通配符。
