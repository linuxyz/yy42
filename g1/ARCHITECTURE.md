# g1 实现结构

g1 的解释器与 QBE 编译器使用 Y1 编写，可以通过 g0 执行，也可以生成 native executable。两者共用 lexer、parser、semantic analysis 和 overload resolution。解释器执行 typed plan 或准备后的 AST，编译器检查目标类型与操作并生成 QBE IL。命令与功能边界见 [README](README.md)。

## 前端与解释器

| 文件 | 职责 |
| --- | --- |
| `src/unicode.y1`、`tokens.y1`、`lexer.y1` | Unicode 名称、符号、引号、注释、转义和 token |
| `src/ast.y1`、`parser.y1` | 类型、声明、Pratt 表达式及语句 AST |
| `src/semantics.y1` | 执行前常量处理、sizeof 布局、switch 标签与控制流检查 |
| `src/value.y1` | Value、Cell、Place、复制、形状与位置有效性 |
| `src/positions.y1` | 位置返回的局部静态检查 |
| `src/operators.y1` | 数值字面量及运算 |
| `src/scalar.y1` | Typed register plan 与执行器 |
| `src/function_vm.y1` | 完整函数的 typed plan、frame 和直接调用 |
| `src/runtime.y1` | 调用、控制流、对象、方法和模块执行 |
| `src/host_support.y1`、`host.y1` | 宿主参数转换及生成的内建适配器 |

Lexer 直接扫描 UTF-8 source buffer。连续 token table 保存类别、字节范围、位置和 grammar code。Parser 用 code 匹配 ASCII keyword 与 operator，在构造需要文本的 AST 节点时按需解码 source range。延迟解析的函数体记录 source range 与进入时的解析位置，展开时按 byte offset 查找 token。展开阶段结束后释放 token table。REPL 将检查过的 AST 交给执行器。

模块顶层的源码导入在执行前递归准备，在导入语句的位置初始化。语义准备按声明顺序解析常量数组维度和 sizeof 布局，折叠 case 标签，检查重复值及基本控制流，并在 AST 上记录可确定的调用目标和字段位置。`prepare_literals` 缓存字面量，`prepare_regions` 根据声明和形参类型准备符合条件的循环。运行时执行剩余的动态匹配与存储有效性检查。

`Value` 表示普通值；`Cell` 表示可失效的槽；`Place` 表示槽或数组区域及只读限制。`CallResult` 区分普通结果与返回位置。赋值先求全部左侧位置并检查重复目标，再求右值，写回时检查位置有效性。借用位置不延长对象生命周期；方法值保存类接收者，结构体方法借用接收者位置。

数组的 `Value` 保存元素类型、长度、替换代次和按需建立的删除代次。基础类型的缓冲区使用对应宿主类型，例如 `i8[*]`、`i32[*]` 和 `f32[*]`。复合元素使用值引用。元素位置保存数组、下标和捕获时的代次，以区分同一下标重新追加的元素。整数组视图持续引用同一存储，并在赋值时检查形状。数组遍历按开始时长度执行，元素值写入独立的遍历变量槽。模块内类型按模块与声明路径区分，缺省实参使用定义模块环境。函数环境保存参数个数、定义名及只读的参数槽别名，供 `$#`、`$0`、`$n` 查询；模块中的同类 token 使用入口文件和脚本参数。

函数声明注册时尝试构建完整函数的 typed plan。该路径支持 `i32`、`bool` 和 `f64` 标量及多返回值、`i32[]` 和 `f64[]` 的只读及可写形参、分支、循环，以及对已具备 plan 的函数的直接调用。Lowering 将局部变量、临时值和参数绑定到 frame slot，并将直接调用绑定到 plan index。每次调用创建数值 storage 与数组 view，在入口缓存 view 的长度。计划之间传递 raw slot 和 view，通用调用边界负责参数转换和结果包装。数组元素赋值先捕获位置并检查下标和重复位置，再求值和提交。数组结构修改和聚合结果由通用 evaluator 执行。

循环区域同样可以构建 typed register plan。Instruction 连续存储为 struct，声明和 scope 信息由需要它们的 instruction 按索引读取。执行器按需启用整数、浮点、字符、字符串和资源引用的 register buffers。下标逐轴检查边界，并在最终位置访问 typed array buffer 或 aggregate handle。record field 在 lowering 时绑定到声明序号。计划内的 `for ref` 保留来源的只读约束、遍历形状和 view 语义。计划在执行前核对外部绑定，未匹配的区域交给 AST evaluator。

`runtime.Engine` 用 Y1 实现 AST 求值、调用、控制流及模块初始化。解释器通过生成的宿主适配器调用全局内建和系统服务，普通 Y1 标准模块由解释器读取。引导宿主管理执行这些 Y1 对象所需的存储和系统资源。g1 的用户析构和完整生命周期检查不在该支持范围内。

## QBE 模块与符号

`compiler/model.y1` 建立规范化源码模块图，拒绝循环导入；`compiler/qbe.y1` 处理类型并生成 QBE IL；`compiler/builtins.y1` 保存生成的内建目录；`compiler/runtime.il` 提供运行库适配。入口 `compiler_main.y1` 写出模块并调用工具链。

编译器按依赖在前、导入者在后的顺序检查模块和生成 `.il`。原生模式将就绪的 IL 交给有容量上限的子进程队列。每个槽先运行 QBE，再运行 assembler，记录该 module 的标准输出和错误输出。路径保留经转义的逻辑目录，例如 `app/main_2Ey1.il`。共享桥接 `_runtime.il` 独立编译，入口 `_main.il` 最后生成。所有对象准备完毕后发布中间目录，再按 `modules.txt` 中的顺序链接。生成或汇编失败时保留 `.partial` 工作目录。跨模块调用使用全局符号，由本机链接器解析。

`--list-units` 检查 token、顶层导入和模块依赖，输出模块列表。编译模式继续解析所需的函数体并检查类型。IL writer 将数据定义和生成完毕的函数依次写入当前模块文件。每个模块共享相同的 string literal data，符合条件的 `i32` literal table 通过 bulk copy 初始化独立的数组。函数内部用 `join` 组装指令片段。原生链接通过 `link.rsp` 传入对象文件和运行库。

编码函数 E 保留 ASCII 字母和数字，其余 UTF-8 字节（包括下划线）转为 `_HH`。逻辑模块路径含源码后缀；模块前缀为 `y1_m_` 加 E(path)。函数使用 `__f_` 加 E(name) 及 `__s_` 加 E(signature)，全局变量使用 `__v_` 加 E(name)，模块执行入口使用 `__module_main`。

模块初始化状态为未开始、执行中、完成。导入在其源码执行位置触发初始化，每个模块执行一次。独立的 `_main()` 直接调用主文件模块入口；C ABI 的 `main(argc, argv)` 检查公共运行库 ABI、创建上下文、设置程序参数、调用 `_main()` 并销毁上下文。Windows 使用窄字符 argv 入口。

## IR 表示与运行库

i32／u32／bool／char 使用 QBE `w`，i64／u64 和地址使用 `l`，f32／f64 使用 `s`／`d`。bool 在数组和 record 中占一个 byte。64 位整数计算直接生成寄存器运算，有符号和无符号运算保留各自的比较、除法及右移语义。整数检查由生成代码处理。string descriptor 的前两个字段是 UTF-8 数据地址和 byte length，可直接用于 C ABI。动态 descriptor 由引用计数管理，slot、record、数组和函数结果均持有各自的引用。literal descriptor 随 module 存活。`str.len` 返回 UTF-16 code units，遍历产生 Unicode scalar。

数组元素使用 raw storage。descriptor 保存数据、容量、两个维度、owner、generation、活跃位置链头和引用元素标志。struct 元素连续存储，使用按字段对齐计算的 stride。struct 包含 class 字段时，descriptor 保存 retain 和 drop callback，扩容转移已有元素，复制和销毁分别保留和释放引用。struct equality 按字段比较，并把 class 字段传给相同的 cycle-aware equality。数组值复制创建独立存储，view 保留借用关系。

数组访问在模块中直接生成描述符读取、负下标规范化、边界检查、代次检查和地址计算。整数组视图与变长实参共用描述符，访问时读取当前长度。可能改变存储的赋值在栈上登记左侧元素位置，写回时复核有效性并按当前数据地址定位。扩容保留原元素位置，整体替换更新代次，`pop` 使被删除元素的登记位置失效。多返回值通过调用者栈上的隐藏结果区传递。全局标量位置返回传递地址，调用点根据求值或赋值上下文读取该地址或用它定位写入。直接调用先求显式实参，再调用声明模块生成的求值函数取得缺省实参。

内建目录来自统一注册表。native 程序和 g0 共享 `liby1_runtime.a` 中的数值、Unicode 字符串、文件系统、socket 和 process 服务。QBE adapter 将静态已知类型的 scalar 和 descriptor 地址传给公共 runtime，并将多返回值写到调用方的 stack slots。需要直接传递 C string aggregate 的调用遵循 Windows／SysV ABI。

原生文件句柄使用不透明 `class` 引用。一个 QBE `l` 指向保存底层资源指针和引用计数的对象，零表示 `nil`。读取引用保留对象，赋值与函数调用转移持有的引用。覆盖槽、丢弃结果和函数退出释放引用，最后一个引用释放时调用公共运行库关闭底层资源。显式关闭立即影响同一对象的全部别名。`class&` 返回引用槽的地址。普通 `class` 返回值位于赋值左侧时，调用方在语句内创建并释放临时引用槽。文件读取使用逐字节存储的 `u8[*]`，转换成 `str` 时复制字节并校验 UTF-8。

命名类和文件句柄使用同一种引用表示。编译器按字段大小与对齐计算布局。数组字段构造时拥有独立存储。引用数组以连续的 QBE `l` 槽保存对象引用。复制保留元素引用，覆盖和销毁释放原有引用，`pop()` 将尾槽的引用交给调用方。函数退出释放自有的局部引用数组，表达式结束释放用毕的临时引用数组。接收者释放时回收数组字段的数据，描述符继续记录失效状态。借用的字段位置保留引用头到位置使用结束。深比较通过数组把当前对象对的栈路径传给元素比较，使循环结构的比较能够结束。

直接方法是以所属类限定符号的 QBE 函数。调用方在求实参前求接收者，传入一个拥有的对象引用和只读标志。被调用方用该引用实现 `this`，在返回时释放。字段和下标继续携带接收者路径的只读标志。捕获写入位置、改变数组长度以及绑定可写复合形参时检查该标志。

本机编译逐文件运行 QBE，再用 C 工具链汇编和链接。支持 `amd64_win`、`amd64_sysv`；QBE 使用固定优化流程，g1 CLI 不提供优化级别选项。临时字符串与数组由上下文持有至程序结束。完整能力边界以 README 的支持范围为准。
