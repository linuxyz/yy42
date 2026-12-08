# n-body

`n-body.y1`、`.py`、`.js` 实现五天体系统的动量修正、成对引力计算与时间步进。Y1 版本以 [Benchmarks Game Python3 #2](https://benchmarksgame-team.pages.debian.net/benchmarksgame/program/nbody-python3-2.html) 为模板，使用 f64 数组保存状态。许可见 [LICENSE.benchmarksgame](LICENSE.benchmarksgame)。

第一参数为迭代次数，范围 0–50000000，默认 1000。输出初始和最终能量，各保留九位小数。1000 次迭代的输出为：

```text
-0.169075164
-0.169087605
```

从仓库根目录运行，例如 Linux：

```sh
build/g0/y1-g0 examples/benchmarks/n-body.y1 1000
python3 tools/bench_nbody.py --g0 build/g0/y1-g0 --node /path/to/node --report build/reports/n-body.json
```

脚本先校验多个输入，再进行独立进程测量；`--sizes`、`--warmups`、`--repeats` 和 `--cpu` 控制测量条件。浮点比较按脚本的误差阈值执行，检查模式和快速浮点选项须随报告记录。五路比较见 [基准说明](README.md)。
