# 性能基准程序

本目录提供对应的 Y1、Python3 和 JavaScript 实现，用于校验解释执行及 native 代码的结果并测量性能。

| 文件前缀 | 算法与输入 |
| --- | --- |
| `fannkuch-redux` | 逐排列、复制与前缀翻转；n 为 1–12，默认 7 |
| `fannkuch-redux-optimized` | Node #5 串行内核，跳过无需翻转的排列并使用阶乘进位；n 为 1–12，第二参数为正分块数，默认 1 |
| `spectral-norm` | 矩阵谱范数近似，见 [说明](spectral-norm.md) |
| `n-body` | 五天体积分，见 [说明](n-body.md) |

fannkuch 优化版本使用定长数组，分块在单线程内依次执行。n=7 的输出为：

```text
228
Pfannkuchen(7) = 16
```

参考程序：[C #1](https://benchmarksgame-team.pages.debian.net/benchmarksgame/program/fannkuchredux-gcc-1.html)、[Node #5](https://benchmarksgame-team.pages.debian.net/benchmarksgame/program/fannkuchredux-node-5.html)、[Python #8](https://benchmarksgame-team.pages.debian.net/benchmarksgame/program/fannkuchredux-python3-8.html)。作者与许可见 [LICENSE.benchmarksgame](LICENSE.benchmarksgame)。

## 校验与测量

从仓库根目录运行，例如 Linux：

```sh
build/g0/y1-g0 examples/benchmarks/fannkuch-redux-optimized.y1 7 1
python3 tools/test_fannkuch.py --g0 build/g0/y1-g0 --native-compiler build/g0/y1-g0c --node /path/to/node
python3 tools/bench_g1_native.py --node /path/to/node --report build/reports/fiveway.json
```

五路测量需要预先构建 g0、g1 和 QBE。测量条件、结果校验和报告解释见 [性能验证](../../g1/PERFORMANCE.md)。阶段测量及原始报告见 [参考资料](../../docs/reference/implementation-records/README.md)。
