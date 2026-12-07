# fannkuch-redux：解释器性能基准

这里提供两组逐步对应的 Y1、JavaScript 和 Python 实现，均输出校验和及最大翻转次数。

| 文件前缀 | 算法 |
| --- | --- |
| `fannkuch-redux` | C 风格的逐排列、复制与前缀翻转算法 |
| `fannkuch-redux-optimized` | Node #5 的优化串行内核：跳过无需翻转的排列、合并前缀翻转、相邻排列快速交换、阶乘进位 |

第一参数是 n，范围 1–12，默认 7。优化版本的第二参数是分块数，默认 1；支持从阶乘进制偏移启动，分块仍在一个线程中依次执行。Y1 优化版本使用定长数组。三种语言保留对应的算法结构，各自使用正常的数组表示。

参考程序：[C #1](https://benchmarksgame-team.pages.debian.net/benchmarksgame/program/fannkuchredux-gcc-1.html)、[Node #8](https://benchmarksgame-team.pages.debian.net/benchmarksgame/program/fannkuchredux-node-8.html)、[Python #8](https://benchmarksgame-team.pages.debian.net/benchmarksgame/program/fannkuchredux-python3-8.html)、[Node #5](https://benchmarksgame-team.pages.debian.net/benchmarksgame/program/fannkuchredux-node-5.html)。授权及作者信息见 [LICENSE.benchmarksgame](LICENSE.benchmarksgame)。Node #5 官方版本使用多个 worker；本目录提取其串行算法，以下数字均为单进程、单核结果。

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

## g0 的通用优化

前端完成词法、语法和类型检查后，准备字面量值、局部变量槽、定长数组步长及常量下标偏移。运行期不会重新解析数值文本。

已检查的、无调用的窄整数与布尔代码块可以降为寄存器指令，直接使用机器整数及稳定的数组元素槽。控制流分析消除已证明重复的变量有效性检查。整数写入先更新槽中的整数表示，离开执行区域时统一同步通用值；运行期错误也同步此前完成的写入。临时根使用可复用存储，避免数组每次读取都增加持久分配。

这些优化与算法名无关。溢出、越界、只读和位置生命期检查继续生效。有待追踪类对象、有限步数预算或位置返回等情况时使用相应安全执行路径。数组目前仍使用元素槽，后续可以继续研究紧凑数值存储和指令合并。

## 复现

在 Linux 仓库根目录构建，指定本机 Node 和 Python 路径：

```sh
python3 tools/build.py --jobs 4
python3 tools/bench_fannkuch.py --g0 build/g0/y1-g0 --node /path/to/node --python /usr/bin/python3 --directory examples/benchmarks --variant baseline --sizes 8 9 --warmups 1 --repeats 5 --report build/reports/fannkuch-baseline.json
python3 tools/bench_fannkuch.py --g0 build/g0/y1-g0 --node /path/to/node --python /usr/bin/python3 --directory examples/benchmarks --variant optimized --chunks 1 --sizes 9 10 --warmups 1 --repeats 5 --report build/reports/fannkuch-optimized.json
python3 tools/test_fannkuch.py --g0 build/g0/y1-g0 --node /path/to/node --python /usr/bin/python3
```

`bench_fannkuch.py` 使用 Linux 的 CPU affinity 和 `wait4`。`test_fannkuch.py` 可跨平台使用；未提供 `--node` 时只检查 g0 与 Python。`tools/bench_build_g0.py` 用于从仅含 `g0/` 源码的归档构建隔离实验产物，记录编译选项并保留每次实验的执行文件。
