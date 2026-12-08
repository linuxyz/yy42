# g0 视图步长与连续数值区域

进一步贯通表达式寄存器指令后的实现与复测见[混合数值寄存器计划](g0-numeric-ir-20261207.md)。

2026-12-07，基于[n-body perf 与代码分析](nbody-typed-perf-20261207.md)落实重复定位、绑定及语句入口优化。范围为 C11 g0、配套原生运行库和回归；g1、QBE 及语言规范没有改动。

## 实现

1. 数组描述符保存实际 strides，多维数组构造和 slice 建立时计算一次。视图形参直接复用实际描述符，不再每次通过元素总数除以维长重算跨度。一维变长数组的元素步长仍为 1；多维跨度取决于尾部形状，正确处理空存储。常量维度下标直接读取预解析整数，负下标和边界检查继续执行。
2. 数值名称读取使用已检查的声明槽映射，绕过通用 `binding()` 入口；普通槽的 alive 检查在快速路径完成，存储位置仍执行完整有效性检查和别名解析。当前仍保留变量槽及类型分支，没有宣称所有局部变量已压缩为裸寄存器。
3. 准备阶段识别仅含数值声明、赋值、分支、循环及类型化数学调用的区域。数组重绑定、变长操作、用户调用和位置返回不能进入该区域。区域复用数组身份缓存，不缓存可能因扩容而变化的数据地址；进入独立区域及回收后更新缓存代次，运行错误退出执行模式。
4. `number_region_run()` 连续处理区域中的语句控制流，调用共享的 `number_assign()`、`number_initialize()`，省去每条语句经过 `y_exec()` 的临时根、模式切换及 `YFlow` 返回协议。右侧仍使用类型化 AST 求值。有限预算和存在类对象时保持语句、循环及回收边界；先左后右、复合赋值原值、错误前写入及别名可见性保持一致。

私有 AOT SDK ABI 为 7，编译器、头文件与原生运行库须配套。公共运行库 ABI 不变。主要代码在 `g0/runtime/storage.c`、`scalar.inc`、`numeric.inc`、`vm.c` 及 `g0/include/yy42.h`。

## 同机配对测量

RTASCOS1B148，实际主机 c48vkwuuasc1b，Xeon Gold 6148，RHEL 9.7；GCC 11.5.0、C11 `-O2`、静态运行库。固定 CPU 0，各实现预热 1 次、正式测量 5 次，顺序交替，耗时包含进程启动。基线为上一轮最终类型化存储 g0；两个最终基准使用同一执行文件。

| 基准 | 配对基线 g0 | 最终 g0 | Python 3.9.25 `-OO` | Node v26.14.0 |
| --- | ---: | ---: | ---: | ---: |
| n-body，100000 步 | 1.990044 s | 1.661730 s | 1.074494 s | 0.212476 s |
| fannkuch-redux optimized，n=9，单分块 | 0.727659 s | 0.665324 s | 1.067593 s | 0.076424 s |

n-body 耗时减少 16.5%，加速 1.20 倍；当前耗时为 Python 的 1.55 倍。fannkuch 耗时减少 8.6%，比 Python 少用 37.7% 时间。结果限于所列实现和输入。

分阶段测量中，仅加入步长、读取及区域缓存的版本，n-body 为 1.729995 秒，配对基线为 2.027750 秒；fannkuch 为 0.674320 秒，配对基线为 0.710012 秒。它与最终测量属于不同轮次，不能将中位数之差当作语句连续执行的精确独立收益。

原始报告：[最终 n-body](../../examples/benchmarks/results/linux-nbody-numeric-regions-20261207.json)、[最终 fannkuch](../../examples/benchmarks/results/linux-fannkuch-numeric-regions-20261207.json)、[第一阶段 n-body](../../examples/benchmarks/results/linux-nbody-view-plans-20261207.json)、[第一阶段 fannkuch](../../examples/benchmarks/results/linux-fannkuch-view-plans-20261207.json)。最终 n-body 的 21 项正确性检查和 24 次预热／测量、fannkuch 的 24 次运行均正确。

## 诊断与复采样

最终隔离诊断使用 n=10000 与 n=1000 的入口计数差分，排除启动及首次执行。下表为每步增量；不同层级存在嵌套，不能相加视为独立操作数。

| 路径 | 修改前 | 最终 |
| --- | ---: | ---: |
| 通用语句 `execute` | 88 | 0 |
| `y_eval` / 通用表达式 | 0 / 0 | 0 / 0 |
| 通用位置解析 | 0 | 0 |
| `scalar_eval` | 456 | 244 |
| `number_eval` | 581 | 603 |
| `scalar_array` 入口 | 190 | 190 |
| 数组缓存未命中 | 未单独计数 | 0 |
| `y_cell` / `y_alloc` / `y_copy` | 0 / 0 / 0 | 0 / 0 / 0 |
| 连续区域语句入口 | 无 | 201 |

最终分支条件等也可能进入 `number_eval`，其入口次数没有下降；收益来自更少的通用控制流、定位和检查。诊断只证明所列入口，没有证明全部 C 栈临时量都被消除。诊断构建的耗时不用于比较。[完整计数与插桩位置](numeric-regions-20261207/counts.json)。

对最终二进制执行百万步 `perf record -e task-clock:u -F 499`，固定 CPU 0，不启用调用栈，得到 8109 个样本、无丢失，输出与参考一致。`scalar_offset` 反汇编已没有整数除法；此前独立计数的每步 190 次步长除法对应代码已移除。[汇编](numeric-regions-20261207/scalar_offset-asm.txt)、[采样身份与参数](numeric-regions-20261207/perf-summary.json)。

当前自身热点：`number_eval` 28.46%、`number_assign` 11.25%、`scalar_offset` 10.56%、`scalar_cell` 8.71%、`number_region_run` 8.08%、`scalar_eval` 7.37%、`number_initialize` 6.79%、`scalar_array` 6.26%、`number_op` 6.07%。这些是自身采样占比，受内联和函数边界变化影响，不能直接比较百分比推断绝对耗时增减。[原始 perf 报告](numeric-regions-20261207/perf-flat.txt)。

浮点运算尚未贯通为覆盖循环、数组和数学调用的寄存器指令计划，表达式递归、操作分派及剩余槽检查仍是明确的后续方向。当前实现没有 JIT，也没有放宽安全和浮点语义。

## 回归与身份

- 269/269 常规用例，591/591 Y0/Y1 边界用例，66/66 REPL 用例。
- 9969 项整数有效检查及 17 项拒绝检查，无失败；47 项 C11 模块检查通过。
- 存储相关 C11 用例 27 项通过判定，其中 4 项按 `-Ox` 语义跳过，实际编译执行 23 项。
- 27 项底层标量 VM／存储／预算检查通过，其中 4 组预算对照显式比较启用和禁用数值区域时的停止行、步数、标量及数组写入。
- 公共运行库 static/shared 各 10500 项、标准模块各 94 项、144 个类型化内建映射检查通过。
- 最终 Linux SDK 的 n-body 按 `-O0/-O2/-Ox` 编译，n=0、1000 共 6 项执行检查通过。[原生验证](numeric-regions-20261207/native-validation.json)。

新增用例覆盖不同实参存储、二维负下标、三维 slice、空变长数组、别名写入、break/continue、越界、用户调用后的重绑定，以及 REPL 从数值区域错误恢复后替换数组再次执行。

最终 Linux 执行文件 SHA-256：`cf3ea9f06b68ebc08c53b57d4ae5233a5d9d981c9260e643551dbb778efe8624`。源码快照逐文件等于本地 g0，两个基准的源码也与本地核对。[验证清单](numeric-regions-20261207/validation.json)。远端 SDK、原始 perf.data 及诊断程序分别保存在 `/data/codex/yy42/build/numeric-regions-20261207/` 和 `numeric-regions-counts-20261207/`。
