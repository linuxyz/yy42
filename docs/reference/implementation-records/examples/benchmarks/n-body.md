# n-body

以 Benchmarks Game 的 [Python3 #2](https://benchmarksgame-team.pages.debian.net/benchmarksgame/program/nbody-python3-2.html) 为模板，实现 Y1 和 Node.js 版本。模拟太阳、木星、土星、天王星、海王星，时间步长为 0.01；先抵消总动量，输出初始能量，执行 n 步积分，再输出最终能量，保留九位小数。每一步按固定顺序处理十对天体，完成全部速度更新后再更新位置。

- [n-body.y1](../../../../../examples/benchmarks/n-body.y1)：`f64[5,7]` 定长矩阵保存位置、速度和质量，`i32[10,2]` 保存配对索引；循环中不创建天体对象。
- [n-body.py](../../../../../examples/benchmarks/n-body.py)：保留参考程序的天体字典、向量列表、配对引用和计算内核，增加默认输入与范围检查。
- [n-body.js](../../../../../examples/benchmarks/n-body.js)：对应的串行移植，向量使用 `Float64Array`，配对保存向量引用。

三种实现保留配对顺序、速度更新顺序和能量累加顺序。Python 能量计算中的 `**0.5` 在 Y1 和 JavaScript 中使用 `sqrt`；步进内核本来就使用 `sqrt`。数据表示不同，结果反映这些具体实现的性能。作者和授权见 [LICENSE.benchmarksgame](../../../../../examples/benchmarks/LICENSE.benchmarksgame)。

第一参数为整数 n，范围 0–50,000,000，默认 1000。官方[任务说明](https://benchmarksgame-team.pages.debian.net/benchmarksgame/description/nbody.html)以 n=1000 校验格式与能量，绝对误差容限为 `1e-8`，性能输入为 50,000,000。n=1000 的期望输出：

```text
-0.169075164
-0.169087605
```

```sh
build/g0/y1-g0 examples/benchmarks/n-body.y1 1000
python3 -OO examples/benchmarks/n-body.py 1000
node examples/benchmarks/n-body.js 1000
```

## 测量方法与复现

`tools/bench_nbody.py` 先对 n=0、1、10、100、1000 进行跨实现校验，再检查每次性能运行的退出状态、输出格式和两行能量。Python 提供各输入的参考输出，n=1000 另与官方结果比对。绝对误差容限为 `1e-8`。

每个样本独立启动进程，固定同一 CPU，预热一次后轮换顺序测量五次，取中位数。实际耗时包括启动、解释器前端及输出；Python 使用 `-OO`，Node 保留正常 JIT。记录 CPU 时间、峰值 RSS、退出状态、输出、执行文件和源码 SHA-256、g0 构建选项。g0 地址空间上限为 2 GiB，每次运行超时为 180 秒，未隔离主机其他负载。

```sh
python3 tools/bench_nbody.py \
  --g0 /data/codex/yy42/build/numeric-moves-20261207/sdk/y1-g0 \
  --node /data/codex/yy42/build/fannkuch/node --python /usr/bin/python3 \
  --sizes 10000 100000 1000000 --warmups 1 --repeats 5 --cpu 0 \
  --report examples/benchmarks/results/linux-nbody-20261207.json
```

## 寄存器计划实测（2026-12-07）

混合数值寄存器计划下，十万步耗时中位数为 0.726942 秒，百万步为 7.247161 秒；同轮 Python3 分别为 1.065550、10.584445 秒。百万步相对上一轮 g0 的配对基线 16.570086 秒加速约 2.29 倍。诊断确认稳态循环不再调用数值 AST 求值入口。详见[寄存器计划实现与验证](../../docs/benchmarks/g0-numeric-ir-20261207.md)和[完整原始测量](results/linux-nbody-numeric-ir-final-20261207.json)。fannkuch 同轮出现 6.8% 回退，已在报告中记录，不能将该收益推广到所有程序。

## 连续数值区域实测（2026-12-07）

数组视图复用跨度与绑定、连续执行数值语句后，同机十万步耗时中位数为 1.661730 秒，配对基线为 1.990044 秒，Python3 为 1.074494 秒，Node.js 为 0.212476 秒。当前下标计算没有步长整数除法，稳态通用语句入口和数组缓存未命中增量均为零。详见[实现与完整验证](../../docs/benchmarks/g0-numeric-regions-20261207.md)和[原始报告](results/linux-nbody-numeric-regions-20261207.json)。

## 类型化存储实测（2026-12-07）

g0 使用原始类型数组存储、预先准备的数值 AST 和直接数值赋值后，同机 n=100000 的五次耗时中位数为 2.017383 秒，配对基线为 3.893065 秒，Python3 为 1.098796 秒，Node.js 为 0.198097 秒。稳态循环中的通用值构造、通用数组定位和堆分配入口调用增量为零。详见[实现、调用计数与完整验证](../../docs/benchmarks/g0-typed-storage-20261207.md)及[原始报告](results/linux-nbody-final-typed-runtime-20261207.json)。本轮仅重测十万步，下面保留此前多输入规模的基线测量。

## 基线实测（2026-12-07）

实际主机名 `c48vkwuuasc1b`，Xeon Gold 6148，RHEL 9.7。使用此前数值搬运优化后的 C11 g0 0.3.0，GCC 11.5.0、`-std=c11 -O2`、静态运行库；执行文件 SHA-256 与 spectral-norm 和 fannkuch 的数值搬运优化测量一致。本次添加基准程序，未改动解释器实现。对照为系统 Python 3.9.25 和 Node v26.14.0。

固定 CPU 0，按上述方法预热一次、正式测量五次。以下是实际耗时中位数，包含进程启动：

| 步数 n | Y1 / g0 | Python3 `-OO` | Node.js | g0 / Python 耗时 | g0 / Node 耗时 |
| ---: | ---: | ---: | ---: | ---: | ---: |
| 10,000 | 0.420308 s | 0.128853 s | 0.127654 s | 3.26× | 3.29× |
| 100,000 | 3.905265 s | 1.108160 s | 0.212693 s | 3.52× | 18.36× |
| 1,000,000 | 39.470475 s | 10.688373 s | 1.073914 s | 3.69× | 36.75× |

百万步的 CPU 时间中位数分别为 39.221420、10.627648、1.058754 秒，峰值 RSS 中位数分别为 9.84、9.84、60.77 MiB。g0 的五次实际耗时范围为 38.401487–39.667538 秒。本次覆盖一万至百万步，官方五千万步性能输入未执行；这里的排名与比值限于本机所列版本及具体实现。

18 项参考输出／交叉校验、54 次性能运行（9 次预热、45 次正式测量）全部通过退出状态、格式和能量检查。本地 Y1 样例已接入 `tools/test.py`，并检查 n=0、1、10、100、1000 与 Python 输出一致，以及两个超范围输入被拒绝。三份程序的全部 35 个初始数值也已核对一致。

后续已在同一主机完成 [perf 采样、热点汇编与执行路径计数](../../docs/benchmarks/nbody-profile-20261207.md)。主要开销出现在通用／数值表达式求值、数组位置解析及通用值构造；浮点循环没有进入数值叶函数寄存器计划。每步有 75 次通用数组下标定位和 70 次通用数值结果构造，实测 `YValue` 大小为 144 字节。稳态循环的 `y_alloc` 和 `y_copy` 调用数没有继续增加。sqrt 数学包装函数自身采样约占 0.14%，其调用周边开销分散在其他函数；不能把主要差距归因于平方根计算本身。

[原始 JSON 报告](results/linux-nbody-20261207.json)保存每次命令、输出、实际／CPU 时间、峰值 RSS、源码与执行文件哈希及构建参数。远端程序和脚本保留在 `/data/codex/yy42/build/nbody-20261207/`。
