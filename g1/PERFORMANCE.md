# 性能验证

性能验证使用 [基准程序](../examples/benchmarks/README.md) 中对应的 Y1、Python3、JavaScript 算法。比较入口包括 g0 解释执行、g0 C11 native 的三个优化档位、g1 QBE native、Python3 和 Node.js。QBE 本身及 g1 CLI 不提供 `-O0/-O1/-O2`，因此 g1 按固定优化流程单列。

## 运行方法

在 Linux 构建 g0、g1、QBE 后，从仓库根目录执行：

```sh
python3 tools/bench_g1_native.py --node /path/to/node --g0-modes 0 1 2 --repeats 5 --report build/reports/benchmarksgame-linux.json
```

脚本使用同一组原始输入，先检查结果，再测量独立进程；固定同一可用 CPU，执行预热并轮换运行顺序。耗时包含进程启动，不包含 native 编译。g0 native 分别使用 `-O0`、`-O1`、`-O2`，g1 native 使用 QBE 固定优化流程；四种 native 配置均保留 Y1 检查，Python 使用 `-OO`，Node 保留默认 JIT。浮点输出按脚本规定的容差校验；报告包含命令、版本、输入、输出、哈希和每次耗时。

解释器交叉测试使用：

```sh
python3 tools/test_g1.py --all
python3 tools/test_g1_scalar_state.py
python3 tools/test_g1_benchmarks.py
```

## 解释结果

解释器、native 代码及宿主运行时的成本应分别测量。g1 解释器由 g0 执行，计时同时包含 g1 执行器和引导宿主的成本；g1 native 执行 QBE 生成的机器码并链接类型化公共运行库。

比较时记录工具链、构建选项、CPU、系统、运行时版本及负载条件。使用同一算法、输入与输出要求，报告中位数和离散程度，并将启动成本与长期循环吞吐区分说明。检查关闭或快速浮点模式的结果应单独标明语义条件。单个算法的结果仅适用于该工作负载。

具体测量与原始记录保存在 [参考资料](../docs/reference/README.md)，其结论限定于报告中记录的源码、工具链与运行环境。
