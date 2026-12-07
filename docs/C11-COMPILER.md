# g0 的 Y1 → C11 编译器

`y1-g0c` 检查 Y0/Y1 程序及其模块，生成 C11，再调用 GCC 或 Clang 生成本机执行文件。默认构建同时提供解释器 `y1-g0`、编译器 `y1-g0c` 和配套 SDK，Windows 执行文件带 `.exe`。默认优化模式为 `-O2`。

```powershell
python tools/build.py
build/g0/y1-g0c.exe --emit-c -O0 examples/algorithms/classic/quick_sort.y1 -o build/quick-c11
build/g0/y1-g0c.exe -O2 examples/algorithms/classic/quick_sort.y1 -o build/quick.exe
build/quick.exe
build/g0/y1-g0c.exe -Ox examples/benchmarks/fannkuch-redux-optimized.y1 -o build/fannkuch.exe
build/fannkuch.exe 8
```

Linux 使用相同选项，执行文件不带 `.exe`。生成程序不读取原 Y1 源文件，不调用解释器；模块和函数体一并生成 C。编译程序不链接词法、语法和类型检查器。

## 命令行和产物

| 选项 | 行为 |
| --- | --- |
| `--emit-c` | 输出 C11 目录，包含 `_main.c` 和每个模块的 `.c/.h` |
| `-o PATH` | 指定 C11 输出目录或执行文件路径 |
| `--keep-c` | 编译后保留 `执行文件路径.c11/` |
| `--cc PATH` | 指定 C 编译器执行文件 |
| `--stdlib PATH` | 指定检查阶段使用的标准模块目录 |
| `--runtime-linkage=static` 或 `shared` | 选择公共运行服务的链接方式；默认 static |
| `--checks=all`、`none` 或名称列表 | 覆盖运行期检查集合 |
| `--fp=strict` 或 `fast` | 覆盖浮点策略 |

编译器选择顺序为 `--cc`、环境变量 `CC`、SDK 中的 `compiler.path`、`cc`。工具链通过 argv 启动，不拼接 shell 命令；选项及全部 C 文件写入 `compile.rsp`，避免模块增多后超过命令行长度限制。头文件、静态库和目标架构必须与工具链兼容；切换工具链时建议构建独立 SDK。

每次成功输出同时写入 `输出路径.build.json`，记录 AOT ABI、优化模式、检查位集合、浮点策略、运行库链接方式、入口、全部 C 源文件、模块路径及导出符号映射、原生依赖。`command` 是展开后的完整选项，`invocation` 是实际使用响应文件的进程 argv。仅输出 C 时两个命令列表为空。当前清单不自动探测工具链版本或记录文件哈希；工具链比较脚本另行保存这些信息。

Windows 遇到非 ASCII 工具链参数路径时，将本次 C 文件、头文件及所需 SDK 文件暂存到 ASCII 临时目录，使用相对路径编译，再通过 Unicode 文件接口复制执行文件。这样兼容内部子进程仍使用 ANSI 路径的链接器。清单中的 `effective_command` 和 `working_directory` 记录实际暂存命令；`--keep-c` 同时保留暂存目录。临时目录可使用 ASCII 短路径；没有可用 ASCII 临时路径时需设置 `TEMP`。

## 模块、目录和符号

每个实际 Y0/Y1 源模块生成一个 `.c` 和一个 `.h`，保留内部模块路径的目录层次。另生成 `_main.c` 装配程序，`_program.h` 声明生成程序的私有共享支持。虚拟内建模块由运行库提供，不生成虚构的源模块文件。

```text
app/main.y1       → app/main.c       + app/main.h
app/utils/math.y1 → app/utils/math.c + app/utils/math.h
lib/std/fs.y1     → lib/std/fs.c     + lib/std/fs.h
                   _main.c
                   _program.h
```

内部路径的 `app/` 相对入口文件所在目录，`lib/` 相对选定标准库根目录。上级路径分量在输出目录中转义，不生成实际的 `..` 跳转。Y1 后缀在输出文件名中省略，Y0 后缀保留并转义。文件路径分量使用下述字节转义；Windows 设备名额外加 `_00` 前缀。因此含下划线、空格、标点和 Unicode 的路径仍能生成安全、可区分的 ASCII 文件名。

定义 `E(s)`：对 UTF-8 字节保留 ASCII 字母和数字，其他字节编码为 `_HH`，使用大写十六进制。下划线也编码，避免原名字形似转义序列时碰撞；不作 Unicode 归一化或大小写折叠。

| 实体 | C 标识符 |
| --- | --- |
| 模块前缀 | `y1_m_` + `E(内部模块路径，包含源后缀)` |
| 模块全局执行函数 | 模块前缀 + `__module_main` |
| 导出函数 | 模块前缀 + `__f_` + `E(名字)` + `__s_` + `E(规范签名)` |
| 导出变量／类型 | 模块前缀 + `__v_`／`__t_` + `E(名字)` |
| 头文件保护宏 | 模块前缀 + `__HEADER` |

例如 `a_b` 编码为 `a_5Fb`，`a_5Fb` 编码为 `a_5F5Fb`，`测` 编码为 `_E6_B5_8B`。签名包含实参类型、只读约束、数组形状、结果类型和位置返回约束，忽略参数名及缺省值；具名复合类型使用所属模块和类型名，匿名类型使用定义位置。签名不依赖重载出现顺序和本机绝对目录。

模块头文件仅导出语言可见的变量、类型与函数，不导出导入绑定和下划线私有名字。所有链接符号与头文件保护宏都包含模块身份。模块自身 `.c` 包含同目录头文件，跨模块引用包含准确的相对头文件路径，不包含其他 `.c`。同名模块在路径、保护宏和 C 符号三处均可区分。

当前头文件使用配套 SDK 的托管表示：函数入口为 `YValue fn(Y*, YVec)`，参数向量交替包含值与位置；多返回值和返回位置通过上下文传递。变量声明为 `extern YBinding *`，类型声明为 `extern YType *`。它们对应实际模块存储和函数，可供独立编译单元使用；不是对外承诺稳定的普通 C FFI 接口，也尚未全部降为裸 C 标量／结构体签名。

每个模块的全局执行函数保留原顶层语句顺序，执行到 import 时调用目标模块的全局执行函数，并以程序上下文中的模块状态保证只执行一次。所有模块描述先分配并连接，这一准备过程不执行用户顶层语句。`_main.c` 完成准备后只启动入口模块，退出时统一回收资源。

各 `.c` 可以分别编译成 `.o` 再链接。当前描述连接仍包含全程序对象编号，因此不能把某次程序构建的系统模块 `.o` 直接当作跨程序复用的预编译 SDK。提供可复用的 `.h + .a` 还需要独立模块描述及版本化注册／导入接口；不应把目录拆分等同于完成该接口。

静态链接程序无需附带 `y1_runtime.dll`／`liby1_runtime.so`。动态链接时驱动复制公共运行库到程序目录；Linux 设置 `$ORIGIN` 搜索路径。普通 C ABI 调用仍需平台 libffi 运行库；Windows 按需复制 `libffi-8.dll`。

程序嵌入所用 `libraries.conf` 映射，不在运行时读取编译 SDK。相对 SDK 的外部库映射在 C 输出目录的 `_runtime/` 中暂存，并在原生构建时部署到 `执行文件路径.lib/`；程序移动时同时移动该目录。绝对库映射保留指定位置，裸库名交给系统加载器。间接动态库依赖按平台部署。仅输出 C 后自行链接时，按清单将 `_runtime/` 中的文件部署到目标执行文件的 `.lib/` 目录。

模块顶层 `$0` 保留入口源文件的绝对路径，作为程序数据保存，不要求源文件仍存在；运行文件和动态依赖定位使用实际执行文件路径。函数内 `$0` 为定义名字，`$#` 为声明形参数量。缺省参数在定义模块上下文中求值，按普通实参规则处理复制、借用、只读约束和临时值生命期。

## 优化和检查

| 模式 | 当前 Y1 代码生成 | 可选运行期检查 | C 编译选项 |
| --- | --- | --- | --- |
| `-O0` | 已检查节点生成独立 C 操作及显式控制流 | 全部开启 | `-O0`，严格浮点 |
| `-O1` | 增加窄整数、布尔和浮点运算的直接 C 降级 | 全部开启 | `-O1`，严格浮点 |
| `-O2` | 增加合格数值区域的 C 寄存器、基本块和跳转 | 全部开启 | `-O2`，严格浮点 |
| `-Ox` | 使用数值区域生成路径并关闭可选检查 | 默认关闭 | `-O3 -ffast-math` |

`-O0/1/2` 保留溢出、越界、生命期、求值顺序和可观察资源行为。检查作用于生成操作和程序独立的运行上下文。类型、名称、重载、可写性及 `const` 检查在所有模式下保留。

可选集合为 `overflow`、`division`、`shift`、`bounds`、`shape`、`nil`、`lifetime`、`duplicate-target`、`finite`，分别控制整数溢出与转换、除零、移位、下标、形状、空引用、位置有效性、重复赋值目标及非有限浮点诊断。

`-Ox` 面向满足语言前置条件的程序。关闭的检查不再保证给出语言诊断；违规输入可能产生错误结果或本机故障。快速浮点允许重结合及有限数假设，不保证与严格模式逐位一致。分配失败、系统服务错误、FFI 协议、引用计数、资源析构、短路和左到右求值仍保留；部分通用库防御检查也仍存在。

```powershell
build/g0/y1-g0c.exe -Ox --checks=bounds,lifetime --fp=strict app.y1 -o build/app.exe
build/g0/y1-g0c.exe -Ox --checks=all --fp=strict app.y1 -o build/checked.exe
```

选项按出现顺序生效；优化模式重置其缺省检查和浮点策略，后面的覆盖选项再修改它。`finite` 检查与快速浮点冲突，必须指定 `--fp=strict`。

当前未启用 LTO，也未提供 `--cpu=native`。通用结构体和数组仍采用托管表示；完整 SSA、跨函数内联、逃逸和范围分析尚未实现。C 选项含义见 [GCC 文档](https://gcc.gnu.org/onlinedocs/gcc/Optimize-Options.html) 和 [Clang 文档](https://clang.llvm.org/docs/UsersManual.html)。

## 生成路径和共享语义

```text
Y0/Y1 → 共享前端检查和位置解析
      → 标记读值／定位／语句操作，收集类型与绑定
      → 生成 C 函数、控制流和静态描述
      → GCC / Clang
      → 本机程序 + liby1_native + y1_runtime
```

通用路径为需要执行的操作生成 C 函数，通过已设置的函数指针进入。函数体、循环、分支及赋值操作为 C 控制流；保留的节点、类型、位置和绑定描述供运行服务使用，运行时不按 AST 种类解释执行。模板从共享 VM 语义提取，原生库以 `Y1_AOT_ONLY` 构建，排除解释执行及前端入口；缺少生成操作时直接诊断。

`-O2/-Ox` 将合格数值计划生成 C 局部寄存器和基本块跳转，循环不解释寄存器指令。数值区域要求没有待追踪类对象、没有有限步数预算且当前函数不返回位置；过大计划及不支持的慢速定位路径使用通用生成 C 路径。读取、写回、初始化及数组基址辅助函数与解释器共享；错误退出前同步已完成的数值写入。

数组、类、视图、函数值和返回位置复用带类型的托管表示及所有权规则。定长下标可复用前端已计算的偏移，通用数组仍保留稳定元素槽。内建适配器和 C ABI 与解释器共用，`g0/builtins/table.def` 继续是签名与绑定的集中来源。

```y1
values[index()] = left() + right();
```

赋值先定位全部左侧，再求右值，完成转换后写回。上述表达式先调用 `index()`，再调用 `left()`、`right()`；严格模式在定位和写回时检查位置。生成器使用有序 C 语句，避免依赖 C 函数实参的求值顺序。多目标赋值、位置返回、类引用槽及数组区域使用相同规则。

## SDK 和源码

| 文件／目录 | 职责 |
| --- | --- |
| `g0/compiler/driver.c` | 选项、前端调用、工具链驱动、部署和清单 |
| `g0/compiler/emit_c.c` | 描述收集、C 操作及数值基本块生成 |
| `g0/compiler/modules.inc` | 模块归属、头文件、目录、初始化和程序装配 |
| `g0/compiler/names.c` | UTF-8 字节转义、模块相对路径、规范签名和导出符号 |
| `g0/compiler/libraries.c` | 外部库配置、运行依赖收集、复制与清理 |
| `g0/compiler/stage.c` | Windows Unicode 路径的 ASCII 编译暂存与结果部署 |
| `tools/generate_c_templates.py` | 从共享执行语义生成 `templates.inc` |
| `g0/include/compiler.h` | 编译选项及输出接口 |
| `g0/include/y1_aot.h` | 生成 C 使用的私有运行接口 |
| `g0/include/scalar_plan.h` | 解释器与 C 后端共用的数值计划 |
| `g0/runtime/types.c` | 环境、类型与绑定支持，不依赖解析器 |
| `g0/frontend/builtins.c` | 前端解析内建声明及系统模块 |
| `liby1_native.a` | 不含前端和解释执行入口的语言运行支持 |
| `liby1_runtime.a`／DLL／SO | 独立公共服务 |

SDK 包括执行文件、两个运行库、私有头文件、内建描述、标准模块及 `compiler.path`。生成 C 检查 `Y1_AOT_ABI`，并链接对应 ABI 编号的运行符号，使头文件或原生库不匹配时在编译或链接阶段失败。当前私有 ABI 为 2，它不是稳定的公共扩展 ABI。公共服务 ABI 见 [RUNTIME.md](RUNTIME.md)。

## 验证和性能边界

```powershell
python tools/test_compiler_modes.py build/g0/y1-g0c.exe
python tools/test_compiler_modules.py build/g0/y1-g0c.exe
python tools/test_compiler_deployment.py build/g0/y1-g0c.exe
python tools/test_compiler.py --modes 0 1 2 x
python tools/test_compiler.py --all --corners --modes 2 --jobs 3
python tools/bench_c_toolchains.py --n 8 --repeats 5
```

模式测试覆盖检查恢复、编译期约束、独立执行及动态运行库；运行前删除输入 Y1 文件。语义测试检查结果、错误阶段及错误前效果，包含位置返回、g1 执行样例、类和 C ABI。`--all` 纳入 173 个算法与语言样例，`--corners` 纳入 Y1 边界。`-Ox` 跳过要求关闭的检查报错的运行期错误用例。

大型程序按模块生成独立编译单元，描述初始化再拆分为小函数；后续仍需压缩描述、合并重复操作，并降低大型模块自身的 C 编译成本。完整 g1 原生执行及自举能力以实际完成的构建和运行验证为准。

Windows LLVM-MinGW 与 w64devkit 的正确性、运行时间、体积及 DLL 依赖比较见 [工具链实测](C11-TOOLCHAINS.md)。

审查发现、对应语义边界和覆盖用例见 [C11 生成逻辑审查](C11-REVIEW.md)。
