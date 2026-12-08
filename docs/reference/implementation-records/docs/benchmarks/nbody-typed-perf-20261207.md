# n-body 类型化执行后的 perf 与代码分析

依据本次分析完成的实现、配对测量和复采样见[视图步长与连续数值区域](g0-numeric-regions-20261207.md)。

2026-12-07，在 RTASCOS1B148（实际主机 c48vkwuuasc1b，Xeon Gold 6148）对当前 g0 做两次独立采样。生产 g0 实现没有改动。本报告分析[类型化存储与 AST 执行](g0-typed-storage-20261207.md)完成后的剩余开销。

## 采样与身份

使用 `/data/codex/yy42/build/final-typed-runtime-20261207/sdk/y1-g0`，SHA-256 为 `84b49028a8ad363a4cd89c4249355b6d666f5792ceb02074fbf5fdb9a8237661`，与最终 n-body、fannkuch 配对性能测量的执行文件相同。源码包 SHA-256 为 `b6bf0be96c6bc1feb0b81d9d796e94ec02967f87f67fbf3d4cedcbba7d1bd102`。构建为 GCC 11.5.0、C11 `-O2`、静态运行库。

采样命令如下，两次使用不同的输出数据文件，顺序执行：

```sh
perf record -e task-clock:u -F 499 -o g0.data -- \
  taskset -c 0 /data/codex/yy42/build/final-typed-runtime-20261207/sdk/y1-g0 \
  /data/codex/yy42/build/nbody-20261207/examples/benchmarks/n-body.y1 1000000
perf report --stdio --no-children --percent-limit 0.1 -i g0.data
```

两次百万步输出均为 `-0.169075164`、`-0.169086185`，与已存参考一致。没有启用调用栈；占比是函数自身用户态采样，含编译器内联代码，不是调用链累计占比，也不能直接作为某项优化的预计收益。两次报告均显示无样本丢失。硬件 cycles、instructions、branches、branch-misses、cache-misses 在该环境仍显示 `not supported`，不能据此判断 IPC、缓存未命中或分支误判率。采样运行不作为新的无插桩性能基准。

[第一次报告](nbody-typed-perf-20261207/g0-flat.txt)、[第二次报告](nbody-typed-perf-20261207/g0-repeat-flat.txt)、[执行文件与参数](nbody-typed-perf-20261207/summary.json)、[硬件计数器状态](nbody-typed-perf-20261207/hardware-stat.txt)。原始数据保存在远端 `/data/codex/yy42/build/nbody-typed-perf-20261207/g0.data` 和 `g0-repeat.data`。

## 主要热点

| 函数 | 第一次自身采样 | 第二次自身采样 | 对应工作 |
| --- | ---: | ---: | --- |
| `number_eval` | 17.99% | 17.93% | 递归分派数值 AST |
| `scalar_offset` | 12.75% | 14.41% | 多维下标、负下标、边界和步长 |
| `scalar_eval` | 12.05% | 11.01% | 整数下标、循环条件及标量表达式 |
| `number_assignment` | 9.92% | 9.54% | 数值赋值执行与存储 |
| `scalar_array.isra.0` | 7.77% | 7.49% | 数组绑定、槽和存储有效性 |
| `execute.constprop.0` | 7.75% | 7.63% | 通用语句和循环控制 |
| `y_exec` | 6.32% | 6.26% | 语句入口、模式与临时根维护 |
| `y_cell_alive` | 5.80% | 5.07% | 位置有效性 |
| `number_op` | 4.91% | 5.43% | 数值运算与结果检查 |
| `number_get` | 4.81% | 4.71% | 数值槽读取与类型分支 |
| `binding` | 4.13% | 4.43% | AST 声明到当前帧绑定 |
| `y_storage_alive` | 1.83% | 2.04% | 数组及视图源有效性 |
| `y1_math_sqrt` | 0.34% | 0.43% | 平方根公共运行库入口 |

两次排序大致稳定。通用 `YValue` 构造已经不是本例的主要热点；剩余成本主要是类型化 AST 的解释框架和重复定位。平方根入口的自身占比低，但这里没有完整调用栈，不能把该数字解释为 sqrt 调用链的全部成本。

## 1. 二维视图每次访问仍计算步长除法

`g0/runtime/scalar.inc:145` 的 `scalar_offset()` 在类型没有预计算 strides 时执行：

```c
stride = node->a->type->strides ? node->a->type->strides[i]
       : i + 1 == array->rank ? 1
       : length ? stride / (size_t)length : 0;
```

`advance()` 的 `system` 和 `pairs` 分别为 `f64[,]`、`const i32[,]`。`g0/runtime/types.c` 只为形状完全固定的类型生成 strides，所以这两个视图的类型没有 strides。即使调用者传入的是固定的 `[5,7]` 和 `[10,2]` 数组，实际形状也没有转换成可复用的访问计划。

例如 `system[a,3]`，每次都重新读形状、求值下标、处理负数和边界，然后从元素总数除以第一维长度算行跨度。第二个下标是字面量，也仍进入 `scalar_eval()`。由于不是所有下标都固定，现有 `fixed_index` 整体常量折叠无法处理这种部分固定访问；且该准备逻辑位于排除浮点结果的 `scalar_tree()` 中，浮点索引也不能充分复用它。

[热点汇编](nbody-typed-perf-20261207/scalar_offset-asm.txt)中存在整数 `div %rsi`，紧随其后的指令获得该函数自身样本的 43.40%。采样存在指令归因偏移，不能精确断言除法独占多少时间，但源码、汇编和额外诊断共同确认它在热路径反复执行。

在隔离诊断源码中，仅对上述 `stride / length` 表达式增加计数，n=1000 为 190266 次、n=10000 为 1900266 次，差分为**每步 190 次，百万步 1.9 亿次**。[计数与构建命令](nbody-typed-perf-20261207/division-counts.json)。诊断程序输出正确，其耗时不参与性能比较。

建议在数组存储／视图描述符构造或函数入口绑定时计算跨度，访问时直接读取；AST 预先区分维数和常量下标，二维访问执行 `row * row_stride + column`。视图偏移、负下标和边界语义仍须保持。未知形状意味着绑定时确定跨度，不要求每次元素访问重算。

## 2. 已知局部标量仍经过通用位置检查

`g0/runtime/numeric.inc:234` 的 `number_eval()` 对普通局部变量的主要路径是：

```c
return number_get(y, binding(y, n)->cell, loc);
```

`binding()` 再判断作用域并从当前帧取绑定；`number_get()` 调用 `scalar_cell()`，检查 alive、沿 alias 解引用，然后区分浮点和整数，浮点再区分 32/64 位。[绑定汇编](nbody-typed-perf-20261207/binding-asm.txt)、[读取汇编](nbody-typed-perf-20261207/number_get-asm.txt)。

对 `advance()` 自己声明的 `f64 dx/dist/mag` 等局部槽，类型、槽号、是否可能为别名位置在准备阶段已有足够信息。这些私有局部槽在当前调用帧执行期间有效，可以使用确定槽号的 f64 加载。对于引用形参、外部存储或返回位置，仍保留相应检查。不能不加区分地删除所有位置有效性检查。

数组入口也反复走 `scalar_array()`。已有数组缓存仅在 `y->scalar_running` 时启用，而 `y_exec()` 对预绑定数值赋值和通用执行路径明确将该标志置为 false。因此浮点混合区域不能持续受益于整数执行区域的缓存。应建立数值区域自己的绑定和缓存有效范围；缓存不应仅依赖“正在执行整数区域”这一模式。

## 3. 静态类型尚未充分落实为具体执行指令

`number_eval()` 仍按节点 kind 分派、递归求两个子节点，再调用 `number_op()`。后者还检查整数或浮点、具体操作码、f32 或 f64。[求值汇编](nbody-typed-perf-20261207/number_eval-asm.txt)、[运算汇编](nbody-typed-perf-20261207/number_op-asm.txt)。这些分类多数可在准备阶段完成。有限数检查、除零检查及规定的舍入仍属于运行语义，需要保留。

当前 `NumberFrame` 的槽数组及 `number_plan.inc` 只覆盖受限的单返回数值叶函数，直线指令计划不支持数组、分支、循环和普通调用。`advance()` 返回 void、带数组形参和循环，不能进入该路径。已有稳态计数仍是每步 581 次 `number_eval`、456 次 `scalar_eval`，数值叶函数计划调用为零。

建议生成明确的 `LOAD_LOCAL_F64`、`LOAD_ARRAY_F64_2D`、`MUL_F64`、`STORE_ARRAY_F64_2D`、跳转等类型化指令，或同等作用的专用执行计划。用统一的整数／浮点数值区域覆盖混合循环。调用时绑定当前帧与数组描述符，执行期间不再反复从完整 AST 重建这些信息。无需生成机器码也能实现这种改进。

## 4. 语句入口边界仍过密

`y_exec()` 每次保存临时根数量、检查回收条件、初始化 `YFlow`、选择执行路径并切换 scalar 模式，结束时再恢复。`execute()` 通过该入口递归执行块、循环体及循环更新。因此预绑定一个数值赋值处理函数，只消除了赋值内部的部分成本，没有消除外围入口。[入口汇编](nbody-typed-perf-20261207/y_exec-asm.txt)。

`YFlow` 是控制流和结果容器，不是每语句一个完整 `YValue`。这里的问题是无返回值数值语句仍经过通用语句协议，而非重新出现大量值包装。

将纯数值代码块或循环作为连续执行区域，可把临时根、回收和模式边界移到必要的入口、出口及副作用调用处。仍须保持有限步数预算、错误发生顺序、先左后右、别名可见性，以及错误前已完成写入的可见性。

## 建议实施顺序

1. 独立改进视图 strides 和部分固定下标计划，消除已精确计数的步长除法；同时覆盖负下标、零长度、slice、不同形状实参及无效位置测试。
2. 为已证明有效的普通局部槽和数组绑定生成直接访问计划，明确区域跨调用、重绑定、删除和扩容时的失效规则。
3. 贯通整数／浮点寄存器执行区域，覆盖数组、sqrt 等有签名的数学操作、分支、循环及 void 函数，减少数值 AST 和语句入口分派。

优先处理重复定位和执行框架，再评估 SIMD。这里尚未做消融实现，采样百分比不能相加成为可承诺的提速。没有硬件缓存数据，不把热点归因于缓存未命中；也不通过放宽安全或浮点语义获取本轮结论。
