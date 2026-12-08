# spectral-norm

`spectral-norm.y1`、`.py`、`.js` 使用相同的幂迭代算法近似矩阵谱范数，矩阵元素按索引计算，无需存储整个矩阵。Y1 实现以 [Benchmarks Game Python3 实现](https://benchmarksgame-team.pages.debian.net/benchmarksgame/performance/spectralnorm.html) 为参考；许可见 [LICENSE.benchmarksgame](LICENSE.benchmarksgame)。

第一参数为矩阵维度 n，范围 1–10000，默认 100。输出保留九位小数；n=100 时为 `1.274219991`。

从仓库根目录运行，例如 Linux：

```sh
build/g0/y1-g0 examples/benchmarks/spectral-norm.y1 100
python3 tools/bench_spectralnorm.py --g0 build/g0/y1-g0 --node /path/to/node --report build/reports/spectral-norm.json
```

脚本先校验输出，再按指定大小、预热和重复次数测量；`--cpu` 可固定 CPU。记录的性能只适用于报告中的源码、运行时、输入和构建配置。五路 native／解释器比较见 [基准说明](README.md)。
