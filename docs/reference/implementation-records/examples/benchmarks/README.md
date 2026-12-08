# 解释器性能基准

- 本文记录 fannkuch-redux 的实现及测量。
- [spectral-norm](spectral-norm.md)：以 Python3 单进程实现为基准的 Y1、Python3、Node.js 对比。
- [n-body](n-body.md)：以 Python3 #2 为模板的五天体浮点积分，比较 Y1、Python3、Node.js。

这里提供两组逐步对应的 Y1、JavaScript 和 Python 实现，均输出校验和及最大翻转次数。

| 文件前缀 | 算法 |
| --- | --- |
| `fannkuch-redux` | C 风格的逐排列、复制与前缀翻转算法 |
| `fannkuch-redux-optimized` | Node #5 的优化串行内核：跳过无需翻转的排列、合并前缀翻转、相邻排列快速交换、阶乘进位 |

第一参数是 n，范围 1–12，默认 7。优化版本的第二参数是分块数，默认 1；支持从阶乘进制偏移启动，分块仍在一个线程中依次执行。Y1 优化版本使用定长数组。三种语言保留对应的算法结构，各自使用正常的数组表示。

参考程序：[C #1](https://benchmarksgame-team.pages.debian.net/benchmarksgame/program/fannkuchredux-gcc-1.html)、[Node #8](https://benchmarksgame-team.pages.debian.net/benchmarksgame/program/fannkuchredux-node-8.html)、[Python #8](https://benchmarksgame-team.pages.debian.net/benchmarksgame/program/fannkuchredux-python3-8.html)、[Node #5](https://benchmarksgame-team.pages.debian.net/benchmarksgame/program/fannkuchredux-node-5.html)。授权及作者信息见 [LICENSE.benchmarksgame](../../../../../examples/benchmarks/LICENSE.benchmarksgame)。Node #5 官方版本使用多个 worker；本目录提取其串行算法，以下数字均为单进程、单核结果。

## Linux 实测

2026-12-06，在用户指定的 RTASCOS1B148、`/data/codex/yy42` 下运行。实际主机名 `c48vkwuuasc1b`，Xeon Gold 6148 2.40 GHz，RHEL 9.7，GCC 11.5、C11 `-O2`，运行库静态链接。解释器未使用 JIT。对照为该机 Python 3.9.25 和 Node v26.14.0，Python 使用 `-OO`，Node 保留正常 JIT。

每次启动独立进程，固定 CPU 0；先预热一次，再交替次序测量 5 次，以下为耗时中位数，包含程序启动。预热运行的结果不计入统计，每个 Node 进程仍独立启动 JIT。所有运行检查标准输出及退出状态。g0 设置 2 GiB 地址空间上限。

| 算法 | n | Y1 / g0 | Python3 | Node.js | g0 比 Python 少用时间 |
| --- | ---: | ---: | ---: | ---: | ---: |
| C 风格 | 8 | 0.1536 s | 0.1947 s | 0.0626 s | 21.1% |
| C 风格 | 9 | 1.4212 s | 1.8349 s | 0.0874 s | 22.5% |
| Node #5 串行内核 | 9 | 0.9586 s | 1.0779 s | 0.0819 s | 11.1% |
| Node #5 串行内核 | 10 | 11.4167 s | 12.9223 s | 0.3433 s | 11.7% |

g0 在上述每一组的 5 次正式测量中都快于 Python3。n=10 时 g0 与 Python 的峰值 RSS 中位数均为 9,872 KiB，Node 为 55,260 KiB。结论限于这里的算法、实现和版本；未测试其他 Python 版本，Node 仍显著更快。

原始报告包含每次时间、CPU 时间、峰值 RSS、输出、执行命令、程序和执行文件哈希及构建选项：

- [C 风格算法](results/linux-baseline-20261206.json)
- [Node #5 串行内核](results/linux-optimized-20261206.json)
- [144 项跨运行时正确性检查](results/linux-correctness-20261206.json)：n=1–8，基础算法及优化算法的 1、2、3、7、720 分块，三种语言全部通过。

## Linux 原生编译与解释执行比较（2026-12-07）

在同一台 RTASCOS1B148 上，以 g0 0.3.0、g0c 0.3.0（AOT ABI 3）、GCC 11.5 SDK、Node v26.14.0 和系统 `/usr/bin/python3` 3.9.25 比较优化串行内核。native 与 g0 使用同一份 Y1；JavaScript 和 Python 使用本目录对应的优化版本，分块数均为 1。

固定 CPU 0，每次启动独立进程，预热一次、轮换顺序测量五次，取中位数；计入启动，不计入原生编译。Node 保留 JIT，Python 使用 `-OO`。全部 60 次运行均核对退出状态、checksum 和最大翻转次数。没有隔离整机的其他负载。

| 执行方式 | n=9 实际耗时 | n=10 实际耗时 | n=10 CPU 时间 |
| --- | ---: | ---: | ---: |
| Y1／g0 解释执行 | 1.0054 s | 12.2729 s | 12.1418 s |
| Y1 → C11 native `-O2` | 0.0775 s | 0.8663 s | 0.8597 s |
| Y1 → C11 native `-Ox` | 0.0435 s | 0.4616 s | 0.4587 s |
| Node.js | 0.0827 s | 0.3444 s | 0.3366 s |
| 系统 Python3 `-OO` | 1.0672 s | 12.7194 s | 12.6489 s |

n=10 时，native `-O2` 为解释执行的 14.17 倍速度、Python 的 14.68 倍速度；Node 为 native `-O2` 的 2.52 倍速度、native `-Ox` 的 1.34 倍速度。n=9 启动开销占比更高，不据此判断稳定计算吞吐量的排名。结果限于本算法和所列版本。

与同日 [g0c 0.2.0 测量](../../docs/benchmarks/linux-fannkuch-native-20261207.json) 的 `-O2` 6.8230 s 相比，0.8663 s 约为其 7.88 倍速度。优化来自通用数值区域的内联常见路径、私有标量寄存器提升、私有定长数组连续存储及退出时写回；`-O2` 保留全部安全检查。本表记录的解释器尚未接入这些表示提升，解释执行的独立测量见下一节。

[原始数据](../../docs/benchmarks/linux-fannkuch-o2-20261207.json) 包含全部测量、CPU 时间、RSS、源码及 SDK 哈希。复现工具为 `tools/bench_fannkuch_native.py`：

```sh
python3 tools/bench_fannkuch_native.py --sdk build/g0 --node /data/codex/yy42/build/fannkuch/node --python /usr/bin/python3 --sizes 9 10 --warmups 1 --repeats 5 --report /tmp/fannkuch-native.json
```

## g0 解释执行的连续存储（2026-12-07）

同一台 Linux 主机、相同 Y1 文件、GCC `-O2`，固定 CPU 0。两份 g0 均直接解释执行：预热一次、交替测量五次，取中位数并逐次核对输出，保留溢出、越界及生命期检查。

| 输入 | 基线 g0 | 连续存储 g0 | 加速比 |
| --- | ---: | ---: | ---: |
| n=9 | 1.0239 s | 0.8122 s | 1.26× |
| n=10 | 12.3192 s | 9.8741 s | 1.25× |

解释器复用 C 后端的私有存储分类和写回机制：私有标量保留在寄存器数组，一维定长数值数组使用连续缓冲；参数数组继续使用共享槽。正常退出、运行错误和通用多维定位边界同步语言值。这里没有本机代码生成，不能套用 native 的加速比。

[原始数据](../../docs/benchmarks/linux-g0-storage-20261207.json)记录每次实际／CPU 时间、源码及两份执行文件哈希。g1 使用同一宿主隔离比较的结果见 [g1 性能测量](../../g1/PERFORMANCE.md)。

## 数值搬运优化后的配对复测（2026-12-07）

在 RTASCOS1B148 上使用与 [spectral-norm 配对测量](spectral-norm.md)相同的两份 g0：基线为 `/data/codex/yy42/build/spectralnorm-fix-20261207/plan/sdk/y1-g0`，数值搬运优化执行文件为 `/data/codex/yy42/build/numeric-moves-20261207/sdk/y1-g0`。GCC 11.5、`-O2`、静态运行库；对照为 Python 3.9.25 `-OO` 和 Node v26.14.0。算法源码保持一致，优化串行内核的分块数为 1。

固定 CPU 0，每个样本独立启动进程，两份 g0 与 Python／Node 轮换顺序，预热一次、正式测量五次，取耗时中位数并计入启动时间。g0 地址空间上限为 2 GiB，整机其他负载未隔离。144 项跨运行时正确性检查，以及下列 96 次基准运行（16 次预热、80 次正式测量）全部核对退出状态、checksum 和最大翻转次数。

| 算法 | n | 基线 g0 | 数值搬运优化 g0 | Python3 | Node.js |
| --- | ---: | ---: | ---: | ---: | ---: |
| C 风格 | 8 | 0.146182 s | 0.133902 s | 0.209725 s | 0.069380 s |
| C 风格 | 9 | 1.541658 s | 1.453441 s | 1.987872 s | 0.087503 s |
| Node #5 串行内核 | 9 | 0.809456 s | 0.747777 s | 1.195554 s | 0.082259 s |
| Node #5 串行内核 | 10 | 9.246592 s | 9.114080 s | 12.692342 s | 0.342064 s |

优化串行内核 n=10 时，当前 g0 比 Python3 少用约 28.2% 时间，Node 仍约为 g0 的 26.64 倍速度。g0、Python、Node 的峰值 RSS 中位数分别为 10.24、10.25、53.86 MiB。

相对基线 g0，四组耗时中位数分别减少约 8.4%、5.7%、7.6%、1.4%。n=10 的 g0 正式样本范围为 8.790–9.383 秒，基线为 9.041–9.592 秒，存在明显重叠；仅凭这五轮不足以证明稳定收益。优化串行内核的主要热循环已经使用整数寄存器与定长数组连续存储，本轮数值载荷写回和参数传递改动的可优化空间较小。这里没有进行逐项耗时剖析，不能把观测到的差异全部归因于值复制。

原始报告保存逐次实际／CPU 时间、峰值 RSS、输出、执行文件及源码哈希，执行文件身份与 spectral-norm 测量核对一致：

- [C 风格算法配对测量](results/linux-fannkuch-moves-baseline-20261207.json)
- [优化串行内核配对测量](results/linux-fannkuch-moves-optimized-20261207.json)
- [144 项正确性检查](results/linux-fannkuch-moves-correctness-20261207.json)

## g0 的通用优化

前端完成词法、语法和类型检查后，准备字面量值、局部变量槽、定长数组步长及常量下标偏移。运行期不会重新解析数值文本。

已检查的、无调用的窄整数与布尔代码块可以降为寄存器指令，直接使用机器整数、合格私有数组的连续缓冲及其他数组的共享元素槽。控制流分析消除已证明重复的变量有效性检查。私有写入保留在数值区，离开区域、运行期错误或进入通用定位器前同步语言槽；失败赋值不覆盖旧值。调用帧复用工作缓冲，临时根也使用可复用存储，避免每次读取都增加持久分配。

这些优化与算法名无关。溢出、越界、只读和位置生命期检查继续生效。有待追踪类对象、有限步数预算或位置返回等情况时使用相应安全执行路径。数组位置和对外值继续使用语言槽，数值区内部可采用连续存储。

## 复现

在 Linux 仓库根目录构建，指定本机 Node 和 Python 路径：

```sh
python3 tools/build.py --jobs 4
python3 tools/bench_fannkuch.py --g0 build/g0/y1-g0 --node /path/to/node --python /usr/bin/python3 --directory examples/benchmarks --variant baseline --sizes 8 9 --warmups 1 --repeats 5 --report build/reports/fannkuch-baseline.json
python3 tools/bench_fannkuch.py --g0 build/g0/y1-g0 --node /path/to/node --python /usr/bin/python3 --directory examples/benchmarks --variant optimized --chunks 1 --sizes 9 10 --warmups 1 --repeats 5 --report build/reports/fannkuch-optimized.json
python3 tools/test_fannkuch.py --g0 build/g0/y1-g0 --node /path/to/node --python /usr/bin/python3
```

`bench_fannkuch.py` 使用 Linux 的 CPU affinity 和 `wait4`。`test_fannkuch.py` 可跨平台使用；未提供 `--node` 时只检查 g0 与 Python。`tools/bench_build_g0.py` 用于从仅含 `g0/` 源码的归档构建隔离实验产物，记录编译选项并保留每次实验的执行文件。

向 `bench_fannkuch.py` 添加 `--baseline-g0 /path/to/saved/y1-g0`，可在同一轮中加入另一份 g0，使用同一 Y1 文件进行配对比较。
