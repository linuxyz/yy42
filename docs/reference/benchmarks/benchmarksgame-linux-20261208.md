# Benchmarks Game：Linux 执行路径比较

基准任务起止（UTC）：2026-12-08T00:03:55.704665+00:00 至 2026-12-08T00:15:25.540234+00:00。

主机 RTASCOS1B148（实际主机名 `c48vkwuuasc1b`），Intel(R) Xeon(R) Gold 6148 CPU @ 2.40GHz，固定 CPU 0。
系统：Linux-5.14.0-611.30.1.el9_7.x86_64-x86_64-with-glibc2.34；cc (GCC) 11.5.0 20240719 (Red Hat 11.5.0-11)；Python 3.9.25；Node.js v26.14.0；QBE 1.3。

## 方法

- 七条执行路径使用对应的 Y1／Python／JavaScript 算法与相同输入；fannkuch 使用 Node #5 的串行内核，不启用 worker。
- 每组一次预热、五次正式测量，轮换执行顺序，每次启动独立进程。表中为墙钟时间中位数，单位秒，含启动、解析或 JIT，排除 native 编译时间。
- g0 解释器及公共运行库以 GCC -O2 构建。g0 native 的 -O0/-O1/-O2 同时决定 Y1 后端降级策略和生成 C 的优化参数；公共运行库相同。
- 四条 native 路径均保留 Y1 安全检查；g0 使用严格浮点。g1 使用 QBE 固定优化流程，没有 -O0/-O1/-O2 三档。Python 使用 -OO，Node 使用默认 JIT。
- 全部 252 次预热及正式样本通过退出状态、标准错误与输出校验；n-body 的两项能量使用绝对误差 1e-8，其余要求输出完全一致。
- 未隔离宿主机其他负载。这些结果仅描述所列程序、输入和版本；小输入受启动及 JIT 成本影响。

## 运行时间（秒）

| 程序 | 输入 n／步数 | g0 | g0 native -O0 | -O1 | -O2 | g1 native QBE | Python3 | Node.js |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| fannkuch-redux 串行优化内核 | 8 | 0.0711 | 1.5440 | 1.3421 | 0.0115 | 0.0095 | 0.1132 | 0.0569 |
| fannkuch-redux 串行优化内核 | 9 | 0.7077 | 16.8981 | 14.9070 | 0.0795 | 0.0635 | 1.0761 | 0.0821 |
| spectral-norm | 100 | 0.1284 | 1.5673 | 1.2546 | 0.0186 | 0.0157 | 0.1430 | 0.0640 |
| spectral-norm | 300 | 1.0506 | 14.2674 | 11.0810 | 0.0908 | 0.1010 | 1.1764 | 0.0781 |
| n-body | 10000 | 0.0842 | 1.5570 | 1.2357 | 0.0169 | 0.0236 | 0.1280 | 0.1227 |
| n-body | 100000 | 0.7302 | 15.0640 | 12.3216 | 0.0944 | 0.0854 | 1.0655 | 0.2077 |

## 结果解释

- 六组中，g0 解释执行均快于本机 Python 3.9.25，速度比约 1.11–1.59 倍。
- g0 -O2 与 g1 QBE 大体处于同一性能量级；Node.js 在 spectral-norm n=300 上最快。
- n-body 10,000 步的 QBE 五次正式样本为 0.0117–0.0286 秒，波动较大；不据此确定两个 native 后端的稳定性能次序。

g0 的类型化数值区域与寄存器循环生成在 -O2 起启用；-O0/-O1 保留大量通用值、位置及调用接口。对应代码位于 `g0/compiler/emit_c.c` 和 `emit_numeric.inc`。因此各档位的差异包含生成代码表示的变化，不能只归因于 GCC 的优化级别。

## 数据与复现

- [原始报告](benchmarksgame-linux-20261208.json)：每次时间、CPU 时间、峰值 RSS、完整命令、编译清单和源码／产物 SHA-256。
- [CSV 表格](benchmarksgame-linux-20261208.csv)：各组墙钟时间中位数，单位秒。
- [输入源码包](benchmarksgame-linux-20261208-source.tar.gz)：本次隔离构建输入；内部 `source-manifest.json` 保存逐文件哈希。
- Linux 工作目录：`/data/codex/yy42-bench-20261208-055250c1`；native 产物：`/data/codex/yy42-bench-20261208-055250c1/build/benchmark-native-9d94b9116c`。

从源码包构建 g0，并在 `build/tools/qbe-1.3/qbe` 准备报告所记录的 QBE 后执行：

```sh
python3 tools/bench_g1_native.py --node /path/to/node --python /usr/bin/python3 --g0-modes 0 1 2 --cpu 0 --repeats 5 --warmups 1 --report build/reports/benchmarksgame-linux.json
```
