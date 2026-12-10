# g0：C11 解释器与 C11 后端

g0 使用 C11 实现 Y0/Y1 的词法分析、语法分析、语义检查、解释执行和 C11 代码生成。支持 Windows x86-64 与 Linux x86-64。语言规则见 [Y0](../NFR-Y0.md)、[Y1](../NFR-Y1.md)；实现细节见 [实现说明](../docs/IMPLEMENTATION.md)。

## 构建与运行

以下命令从仓库根目录执行：

```powershell
python tools/build.py
build/g0/y1-g0.exe examples/language/array_views.y1
build/g0/y1-g0.exe --check examples/language/literals.y1
build/g0/y1-g0.exe
build/g0/y1-g0c.exe -O2 examples/algorithms/classic/quick_sort.y1 -o build/quick.exe
build/quick.exe
```

Linux 使用 `python3 tools/build.py`，执行文件为 `build/g0/y1-g0` 和 `build/g0/y1-g0c`。Windows 默认使用 LLVM-MinGW；显式传入 `--toolchain w64devkit` 可在独立目录构建 GCC 版本。编译器选择、CMake 和部署方式见 [构建说明](../docs/BUILDING.md)。

`y1-g0` 接收 `.y0`／`.y1` 主文件，后续参数传给目标程序。`--check` 只执行装载与检查，`--stdlib PATH` 指定库目录。无参数或 `repl` 进入持久会话，支持多行输入、表达式展示、`:help`、`:type EXPR`、`:cancel`、`:reset`、`:quit`。

`y1-g0c --emit-c` 按模块生成 `.c`／`.h`，另外生成入口 `_main.c`，保留 Y1 检查和严格浮点。本机编译入口调用 C11 工具链生成可执行文件，支持 `-O0`、`-O1`、`-O2`、`-Ox`。前三者保留语言安全检查，`-Ox` 默认关闭大部分检查并启用快速浮点。输出文件、编译选项及限制见 [C11 编译器](../docs/C11-COMPILER.md)。

## 结构与运行库

| 目录／文件 | 职责 |
| --- | --- |
| `main.c` | 文件执行、检查与 REPL 入口 |
| `frontend/` | 词法、语法、类型与语义检查、内建签名装载 |
| `runtime/` | 类型化存储、表达式与语句执行、数值执行计划、对象及位置生命周期 |
| `runtime/shared/` | 独立的类型化公共运行服务 |
| `compiler/` | 模块与符号映射、C11 输出、工具链与链接 |
| `builtins/table.def` | 内建 ID、模块、签名、运行符号、适配方式和副作用 |
| `include/` | 解释器、私有 AOT 支持与公共运行库头文件 |

变量槽和数组元素使用类型化存储；解释器的通用表达式与调用边界使用 `YValue`。数值区域可准备为寄存器执行计划。C11 后端为可整模块降低的标量、函数值和部分命名类生成原始 C 变量、按类型布局的对象及带签名的调用。其余程序使用类型化数值区域及托管值／位置接口，配套 `liby1_native.a` 提供运行服务。

`liby1_core.a` 提供解释器；`liby1_runtime.a` 和 DLL/SO 提供公共服务，默认静态链接。内建注册表统一驱动解释器适配、接口清单和 g1 适配器生成。公共 ABI、所有权和扩展步骤见 [运行库](../docs/RUNTIME.md)、[增加内建函数](../docs/ADDING_BUILTINS.md)。

## 验证

```powershell
python tools/test.py
python tools/test_corners.py
python tools/test_integer.py
python tools/test_runtime.py
python tools/test_repl.py
python tools/test_compiler_modes.py
python tools/test_compiler_modules.py
python tools/test_compiler.py --all --corners --modes 2
```

测试报告写入 `build/reports/`。编译执行的求值顺序、位置有效性和模块边界检查见 [C11 语义验证](../docs/C11-REVIEW.md)。基准程序与测量入口见 [benchmarks](../examples/benchmarks/README.md)。
