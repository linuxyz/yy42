# Y1 公共运行库

`y1_core` 包含前端、VM、值与绑定、内建适配器及 C ABI 调用。`y1_runtime` 提供解释器、C11 程序和 g1 QBE 程序共用的运行服务。公共头文件为 `g0/include/y1_runtime.h`；实现位于 `g0/runtime/shared/`，不依赖 AST、VM、`YValue` 或解释器的错误跳转。基础服务声明在 `y1_runtime.h`，标准服务声明在 `y1_std.h`，目前共同构建为一个运行库。

默认构建同时生成静态库和动态库，`y1-g0` 默认静态链接。Windows 动态库为 `y1_runtime.dll`，导入库为 `liby1_runtime.dll.a`；Linux 为 `liby1_runtime.so`。两种平台的静态库为 `liby1_runtime.a`。解释器库为 `liby1_core.a`。编译程序应按需链接公共运行库。

## 服务与所有权

公共库实现上下文、可替换分配器、UTF-8 编解码、Unicode 标量字符串操作和大小写表、512 位整数中间运算及转换、有限浮点数学、随机状态，以及标准输入输出、格式化、文件目录、socket 和进程服务。解释器的内存分配和 Unicode 编解码也调用这些接口。

`Y1Context`、`Y1File`、`Y1Directory`、`Y1Socket` 为不透明类型。每个上下文拥有自己的随机状态、错误消息、分配记录、程序参数、标准流回调和资源记录。分配器回调必须提供满足 `max_align_t` 的内存。一个上下文同一时刻由一个线程使用；不同上下文可独立使用，不共享随机或错误状态。

`Y1String` 是带字节长度的借用 UTF-8 视图，可以包含 NUL，无需末尾零。它是运行服务的 C 参数约定；Y1 物理布局和 `extern` 规则仍由 NFR 定义。字符串计数与搜索按 Unicode 标量执行。公共库产生的字符串由其上下文拥有，可通过 `y1_free(ctx, pointer)` 提前释放，或随上下文销毁。

调用者的字符串、数组和缓冲只在调用期间借用。`y1_int_*` 使用 `Y1Int` 表达 512 位符号与绝对值中间数；具体 Y1 类型的 8–256 位范围检查由 `y1_int_fits` 及相应转换接口完成。

会失败的接口返回 `Y1Status`，失败后立即读取 `y1_error(ctx)`；成功后不应解读此前的错误消息。除单独注明的接口外，失败时输出参数不可用。公共库不执行 `longjmp`；解释器适配器收到失败状态后，再补上调用位置并进入解释器自己的错误路径。

文件始终按字节模式打开。普通打开失败返回 `Y1_OK` 与空句柄；非法模式、含 NUL 的路径、编码错误返回失败状态。句柄可重复关闭，第二次返回 `false`；关闭后读写返回错误。上下文销毁关闭仍打开的文件。CRT 的 `FILE *` 不穿过库边界，调用者不能使用 `free` 或 `fclose` 处理这些句柄。

## 内建声明

`g0/builtins/table.def` 是签名与绑定的集中来源：

```c
Y_RUNTIME(global_length_str, "", "fn length(const str text) i32;",
          LENGTH, y1_str_length, Y_EFFECT_FAIL)
```

字段依次为显式重载 ID、模块、Y1 声明、适配方式、类型化运行符号及副作用。ID 与表中顺序无关；注册后修改参数名无需改变 ID。每个重载须有唯一 ID。

`Y_RUNTIME` 经 C 宏生成解释器适配器及描述信息；适配器负责值转换、补齐缺省参数、结果封装和可写参数更新。实际语义在类型化函数中实现。可写形参通过 `y_assign` 写入原绑定，数组视图保持别名和形状规则。

当前注册的全部重载均使用 `Y_RUNTIME`。解释器与 C11 后端共用内建适配器。`Y_BUILTIN` 扩展点可供专用 C 处理函数使用；处理函数应只依赖运行服务，避免依赖前端。对象、数组位置、用户函数调用、析构及循环回收在 `liby1_native.a` 中复用，原生构建排除解析器、检查器及 AST 解释执行路径。

描述信息可从以下入口取得：

- C：`y1_builtin_catalog(&count)`，无需加载或初始化解释器。
- CLI：`y1-g0 --list-builtins`。
- 文件：生成的 `lib/builtins.json`，包含 ID、签名、效果、运行符号及适配方式。

编译器根据前端选中的重载 ID 查询绑定，再按 `runtime_adapter` 生成参数转换和调用。`MATH1/2` 对应一元／二元 double 调用；`SUBSTR2/3` 补充是否提供 count；`FIND2/3` 补充缺省起点；`CHOP/CHOMP` 将返回的新字符串写回原形参；`READ/WRITE` 在 Y1 数组和字节缓冲之间转换。进程返回结果结构，socket 就绪列表借用原句柄；解释器适配器恢复原 Y1 对象的身份、顺序和重复项。所有这些转换的解释器实现集中在 `g0/builtins/runtime_adapters.c`。

## 扩展与共享实例

扩展接收宿主的 `Y1Context *` 和 `Y1RuntimeAPI *`。函数表含 ABI 版本与结构大小；扩展先检查两者，再通过表中函数分配、释放或处理宿主的字符串。`y1_runtime_api(version)` 对不支持的版本返回空指针。增加函数表字段时追加到尾部，并明确版本兼容要求。

这种方式允许静态链接 runtime 的 exe 向 DLL/SO 扩展提供运行服务。扩展不需要再链接一份 runtime，也不会把内存交给另一套 CRT 释放。多个模块共享对象时，必须使用同一宿主上下文。扩展自己的其他缓冲，应由扩展提供对应释放方法。宿主根函数表通过 `core_api(version)` 与 `standard_api(version)` 分别提供基础及标准服务函数表，扩展可使用格式化、文件、进程、网络等全部标准服务，保持同一上下文及分配器。函数表来自 `y1_std.h` 的声明，生成器保留已有字段顺序并追加新字段。通用的扩展模块注册／发现协议及 Y1 类、数组、函数回调 ABI 尚未发布。

`tests/native/runtime_extension.c` 是可运行的最小例子：它不链接 runtime，只通过宿主函数表操作字符串。测试覆盖版本拒绝、宿主格式化、宿主分配、宿主释放与动态卸载。

## 构建与验证

```powershell
python tools/build.py
python tools/build.py --runtime-linkage shared --build-dir build/g0-shared
python tools/test_runtime.py build/g0
```

CMake 使用 `-DY1_RUNTIME_LINKAGE=static` 或 `shared` 选择解释器的链接方式；两种运行库均构建。`runtime_static`、`runtime_shared`、`runtime_std_static`、`runtime_std_shared` 四项 CTest 分别运行独立客户端。客户端仅包含公共头文件、链接公共运行库，并加载不链接 runtime 的测试扩展；不链接 `y1_core`。

`y1-g0c` 接入 C11 代码生成。编译程序链接 `liby1_native.a` 及静态或动态公共运行库；前者使用随 SDK 发布的私有语言对象接口，后者继续使用本文的公共服务接口。语言对象接口尚未作为稳定扩展 ABI 发布。`tools/test_compiler.py` 比较编译执行的语言结果与错误，`tools/test_compiler_modes.py` 验证静态／动态链接及检查配置。

## 标准服务上下文

`y1_context_set_args` 复制 Y1 程序参数；解释器排除自身选项后设置它，native 启动代码执行同样的初始化。`y1_process_args` 返回借用视图，保持有效直到下一次设置参数或销毁上下文。解释器将其内容复制为独立的 Y1 返回值。

`y1_context_set_streams` 设置输入、输出、错误输出回调；传空指针恢复控制台服务。读回调的结果须由传入上下文分配，写回调借用输入文本。宿主用 `y1_error_set` 报告回调失败；标准库保留原状态。Windows native 启动程序应按语言的字节流规则初始化 CRT 标准流，解释器启动时完成该初始化。

文件、目录、socket 具有共同资源头，`y1_resource_close` 关闭具体资源，重复关闭返回 false。句柄存储保留到上下文销毁，禁止将句柄交给 `y1_free`。目录使用排序后的名称快照，关闭时释放快照；读出的字符串是独立分配。socket 包装 OS 句柄及地址族，Windows 的 Winsock 初始化按上下文配对清理。

进程服务直接传递 argv。同步运行在 Windows 使用 Unicode 命令行和管道线程，在 Linux 使用 fork/exec 与 poll。字节模式保留任意数据，文本模式校验 UTF-8。子进程提前关闭输入按管道结束处理，POSIX 写入保护调用线程免受 SIGPIPE 终止并恢复原信号屏蔽状态。

`sys/process.start(argv, output, error)` 将 stdout 和 stderr 分别写入指定文件，stdin 立即到达 EOF。`wait_any(children)` 等待 1–64 个未完成的 handle，返回其中一个结束进程的零基下标和 exit code，并消费该 handle。销毁 runtime context 时等待并回收剩余子进程。

静态链接公共库在 Windows 需要 `ws2_32`，Linux 需要数学库和 POSIX 线程支持；CMake 目标传递这些依赖，Python 构建也已配置。SDK 包含两个公共头文件、数学声明文件及生成的基础和标准服务函数表。
