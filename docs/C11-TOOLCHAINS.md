# Windows C11 工具链比较

2026-12-07 在同一台 Windows 主机比较 LLVM-MinGW Clang 23.1.5 与 w64devkit GCC 16.2.0。解释器和 SDK 都以 `-O2` 构建，静态链接公共运行库。GCC 产物目录为 `build/g0c-w64devkit/`，LLVM 为 `build/g0/`。

## 解释器及编译器体积

以下执行文件已经去除符号。

| 产物 | LLVM | w64devkit |
| --- | ---: | ---: |
| `y1-g0.exe` | 473.5 KiB | 529.0 KiB |
| `y1-g0c.exe` | 538.0 KiB | 590.0 KiB |

普通启动和执行没有额外 GCC／C++ 运行库 DLL 依赖。LLVM 使用 Windows UCRT API 集合，GCC 使用 `msvcrt.dll`；两者还导入 Kernel32、Shell32、Winsock。DLL 导入名的数量不同，不等于需要随程序附带同样数量的 DLL。普通 C ABI 调用按需装载 libffi，动态链接公共运行库时另需部署对应 runtime。

## fannkuch-redux

输入为 `examples/benchmarks/fannkuch-redux-optimized.y1`，`n=9`。每组一次预热、九次独立进程，交替工具链顺序，取中位数，包含进程启动。所有结果均核对 checksum `8629` 和最大翻转次数 `30`。原生程序在每种模式下使用完全相同的生成 C，并链接各自工具链构建的 SDK。最终测量开始前已结束大型 g1 编译和 CMake 模式测试；没有控制其他操作系统活动。

| 执行方式 | LLVM 实际耗时 | GCC 实际耗时 | LLVM 进程 CPU | GCC 进程 CPU |
| --- | ---: | ---: | ---: | ---: |
| g0 解释执行 | 1.131 s | 1.319 s | 0.922 s | 1.109 s |
| C11 原生 `-O2` | 0.699 s | 0.773 s | 0.563 s | 0.625 s |
| C11 原生 `-Ox` | 0.717 s | 0.783 s | 0.563 s | 0.641 s |

该样例中 GCC 解释器的实际耗时增加约 16.6%，原生 `-O2` 增加约 10.7%。`-Ox` 没有优于 `-O2`，不能将关闭检查或增加 C 优化等级视为必然加速。一次算法的结果不足以推广到所有程序。

相同原生程序去除符号后的体积：

| 模式 | LLVM | w64devkit |
| --- | ---: | ---: |
| `-O2` | 947.5 KiB | 641.0 KiB |
| `-Ox` | 938.5 KiB | 733.5 KiB |

GCC 的 `-O2` 生成程序约小 32.3%，但它构建的 g0 自身更大。体积结论依赖生成程序的结构，不能仅用解释器体积推断。

`-O1` 的补充测量中两者进程 CPU 中位数均约 12.7–12.8 秒，明显慢于 `-O2`。这暴露了通用生成 C 路径的调用及托管值开销；`-O2` 的数值基本块生成对该样例至关重要。该补充测量实际耗时受到并行负载影响，不用于工具链速度排名。

## 正确性与大型程序

- LLVM 编译执行回归：533/533，包含 173 个算法、语言边界、位置返回、类和 C ABI。
- LLVM 解释器常规回归：267/267。
- w64devkit 解释器边界测试：499/499。
- w64devkit Python 与 CMake 构建的编译策略测试：各 19/19，包含静态／动态运行库及检查恢复。
- Linux GCC 四模式编译用例：216 项中 207 项执行通过、9 项按 `-Ox` 策略跳过；策略测试 19/19。

完整 g1 生成 14 组模块 C／头文件及一个入口 C，C 文件合计约 65 MB，最大模块约 25 MB。模块划分已落实，单模块描述规模及 C 编译成本仍需优化。本页性能表对应记录中固定的工具链快照，没有完整原生 g1 的性能结果；当前模块生成和正确性验证见 [C11 生成逻辑审查](C11-REVIEW.md)。

当前保留 LLVM 为默认工具链，w64devkit 提供独立可用的替代 SDK。此次没有在安静环境中重复完整干净构建，构建耗时不作为工具链选择依据。

## 复现与数据

```powershell
python tools/build.py --toolchain w64devkit --build-dir build/g0c-w64devkit
python tools/bench_c_toolchains.py --modes 2 x --include-interpreters --n 9 --repeats 9
```

已生成比较用执行文件时可增加 `--run-only`，只测运行时间。脚本记录工具链版本、选项、源码与执行文件哈希、DLL 导入、逐次结果及 CPU 时间。

固定摘要见 [测量数据](benchmarks/c11-toolchains-20261207.json)，完整原始运行记录在 `build/reports/c-toolchains-final.json`，补充记录在 `build/reports/c-toolchains-n9-rerun.json`，体积和导入记录分别为 `native-stripped-sizes.json` 与 `sdk-toolchains.json`。
