# C11 g0 实现

默认入口 `python tools/build.py` 从 `g0/` 构建 C11 解释器。Windows 输出 `build/g0/y1-g0.exe`，Linux 输出 `build/g0/y1-g0`；w64devkit 可使用独立产物目录。CMake 工程只启用 C 语言。具体命令见 [构建说明](BUILDING.md)。

## 源码结构

| 目录 | 职责 |
| --- | --- |
| `g0/include/` | 编译与运行上下文、类型和值、内建函数及平台接口 |
| `g0/platform/` | Windows/POSIX 文件路径、标准流和程序定位 |
| `g0/frontend/` | 源文件解码、Unicode 词法、语法、类型与模块检查 |
| `g0/core/` | 内存、UTF-8 和宽整数公共服务的解释器适配 |
| `g0/runtime/` | 值复制与转换、位置绑定、解释执行、资源回收、C ABI |
| `g0/runtime/shared/` | 独立公共运行库：分配、Unicode、数值、字符串、文件目录、进程、网络、ABI 函数表 |
| `g0/builtins/` | 注册表、输入输出、字符串、数学、文件、socket 和进程接口 |
| `g0/main.c` | 命令行、持久 REPL、诊断和执行过程 |

前端构造 AST 并完成检查，运行层执行已检查的节点。用户定义类型的直接字段隐式匹配仅用于函数实参和算术右操作数；前端记录各实参及右操作数选中的字段索引，运行时使用该索引读取或绑定字段。通用类型匹配和值转换不搜索字段，成员查找只检查接收者自身定义的成员。宽整数使用 512 位中间存储，语言中的整数类型保留各自的 8–256 位范围检查。浮点字面量直接舍入到 f32 或 f64；非有限结果按语言错误处理。

数组视图保留原存储绑定，整个变长数组的视图观察当前长度。元素被删除后，已有元素绑定失效；整块视图写入检查形状并保留原数组长度。方法值保存接收者，类接收者按对象身份比较，结构体接收者按位置比较。

类与外部资源由运行系统追踪存活，支持类环和析构。环境、调用帧、临时类值和类方法接收者中的拥有引用参与存活追踪；结构体方法、复合形参及返回位置借用原存储，不延长所属对象的生命周期。函数退出使其拥有的局部位置失效，数组删除、整体替换与对象释放递归使相应内部位置失效。位置在读取及写回前检查有效性，复用物理存储不能恢复已失效的绑定。AST 与普通值的分配内存在解释会话结束时统一释放；外部资源有独立的关闭和释放过程。

## 内建函数

`g0/builtins/table.def` 是内建 ID、签名、模块、运行符号、适配方式及副作用的集中描述。`Y_RUNTIME` 生成类型化公共服务的解释器适配器，当前全部 144 个重载使用 `Y_RUNTIME` 调用公共实现。注册时解析 Y1 签名；调用入口统一校验参数与返回结果。C 处理函数使用 `YBuiltinContext` 和带类型的参数／结果辅助接口；修改参数通过 `y_assign` 检查只读约定与修改标志。

`y1_core` 静态库包含解释器，链接独立的 `y1_runtime`。后者同时提供静态库与 DLL/SO，公共头文件不依赖解释器结构。服务范围、所有权、错误约定与扩展 ABI 见 [公共运行库](RUNTIME.md)。

具体流程见 [增加内建函数](ADDING_BUILTINS.md)，签名见 [内建清单](BUILTINS.md)。构建过程生成系统模块声明并同步接口清单。

## 运行文件

- `y1-g0.exe`：解释器及无参数 REPL。
- `lib/`：系统类型、库映射、Y1 标准模块及生成的 `builtins.json`。
- `liby1_runtime.a`、`y1_runtime.dll` / `liby1_runtime.so`：公共运行服务；解释器默认静态链接。
- `liby1_core.a`：解释器库。
- `libffi-8.dll` / `libffi.so.8`：执行普通 C ABI 外部调用时使用。
- `y1_native_fixture.dll`、`integer_driver.exe`、`builtin_registry_test.exe`：测试产物。

源文件装载处理 UTF-8、UTF-16 BOM 和编码声明；Y0 源文件使用 UTF-8。标准流使用 UTF-8，输出保留给定换行。Windows 使用 Unicode 接口传递系统文本，Linux 使用 POSIX 接口和 UTF-8 文本。

g0 支持具名函数和方法返回 `T&`／`const T&`，包括类引用槽和数组区域。赋值先确定全部左侧位置，再求右值；重复目标在右值执行前报错，写回前再次检查位置。普通类结果可作为临时引用槽赋值，位置结果则修改原槽。map 及用户类型下标协议属于 Y2 库与扩展能力，g0 不提供内置 map。

## 验证

```powershell
python tools/build.py
python tools/test.py
python tools/test_corners.py
python tools/test_integer.py
python tools/test_runtime.py
python tools/test_repl.py
python tools/test_process.py
python tools/test_source_encoding.py
build/g0/builtin_registry_test.exe
python tools/sync_builtins.py build/g0/y1-g0.exe --check
```

算法和语言样例参加正常回归。边界测试分别检查成功执行、检查阶段拒绝和运行期错误；运行期错误必须先通过 `--check`。报告位于 `build/reports/`，边界报告记录执行文件及源文件哈希。

`docs/reference/` 保存参考资料，C++17 参考源码位于其 `c++17/` 子目录，不属于构建源文件集合。
