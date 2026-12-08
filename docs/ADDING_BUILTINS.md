# 增加 C11 内建函数

数值 AST 可在准备阶段绑定 `MATH1/MATH2` 的类型化运行入口，避免普通数值表达式在内建调用处装箱。相关绑定查询位于 `g0/builtins/registry.c`，一元数学入口复用 `g0/include/y1_math.def`；同一类型化入口也用于 `runtime/numeric_ir.inc` 的数学指令，无需为寄存器执行器另写内建实现。未提供数值入口的适配器继续使用统一调用接口。新增适配方式时，应同时检查是否能直接接入已知签名的数值执行路径。

`g0/builtins/table.def` 集中维护重载 ID、模块、Y1 签名、适配方式、公共 C 符号和副作用。当前全部 144 个重载使用 `Y_RUNTIME`，解释器与独立 C11 程序调用相同的公共实现。

## 定义与注册

以增加 `example(f64) f64` 为例：

1. 在 `g0/include/y1_std.h`（标准服务）或 `y1_runtime.h`（基础服务）声明类型化 C 接口。
2. 在 `g0/runtime/shared/` 实现，不依赖 AST、VM 或 `YValue`。
3. 在 `table.def` 增加一项注册，复用已有适配方式。

```c
/* 公共声明 */
Y1_API Y1Status y1_example(Y1Context *ctx,double value,double *out);

/* 注册；MATH1 适配 Y1 的 f64 -> f64 与上面的 C 签名。 */
Y_RUNTIME(global_example_f64, "", "fn example(f64 value) f64;",
          MATH1, y1_example, Y_EFFECT_FAIL)
```

普通函数无需另写解释器处理函数。宏从注册项生成参数读取、类型化调用、状态检查和返回值封装。特殊参数布局可在 `g0/builtins/runtime_adapters.c` 增加适配方式，同类函数复用它。每个重载使用唯一、显式的 ID；模块参数使用 `"sys/fs"` 等模块名。

公共函数用 `Y1Status` 表达错误，使用 `y1_error_set` 保存消息，成功时写入输出参数。不要把解释器错误跳转或 VM 类型带进公共实现。数值运算检查定义域与范围，避免先产生 C 未定义行为再检查结果。

字符串使用显式 UTF-8 字节长度，允许内部 NUL；字符计数和定位按 Unicode 标量。OS 文本单独检查 NUL。数组在公共接口中使用带长度的视图和结果缓冲；可写 Y1 形参由适配器通过 `y_assign` 写回原绑定。

## 内存与资源

`Y1Context` 拥有结果分配，调用者通过 `y1_free` 释放缓冲。资源使用不透明句柄及公共关闭接口，保留重复关闭检查；上下文销毁关闭尚未关闭的资源。标准流回调与程序参数从上下文取得。完整约定见 [公共运行库](RUNTIME.md)。

`g0/include/y1_std.h` 中的声明也生成宿主标准服务函数表。`tools/generate_runtime_api.py` 保留已有字段顺序，并把新函数追加到末尾。移除或修改已发布字段时须明确处理 ABI 版本；新增重载不要求新增 C 实现。

## 构建与检查

```powershell
python tools/build.py
python tools/generate_runtime_api.py --check
build/g0/y1-g0.exe --list-builtins
python tools/sync_builtins.py build/g0/y1-g0.exe --check
python tools/test_runtime.py build/g0
```

构建自动更新宿主函数表、模块声明、`lib/builtins.json`、签名文档和 Vim 名称表，并执行静态／动态链接的独立客户端及扩展测试。新增功能应增加真实的成功、边界和失败用例。语言测试位于 `tests/cases/` 与 `tests/corners/`；公共服务直接调用测试位于 `tests/native/runtime*.c`。
