# 构建 g0

g0 使用 C11。Python 构建入口为 `tools/build.py`，支持 Python 3.9 及以上版本。CMake 工程同样只启用 C。CI 目标为 Windows amd64、Linux x64 和 Linux arm64。

## Windows

默认使用 `C:\DevHome\.tools\llvm-mingw\bin\clang.exe`，输出到 `build/g0/`：

```powershell
python tools/build.py
```

使用 `C:\Apps\w64devkit\bin\gcc.exe`，输出到独立的 `build/g0-w64devkit/`：

```powershell
python tools/build.py --toolchain w64devkit
build/g0-w64devkit/y1-g0.exe --version
python tools/test.py build/g0-w64devkit/y1-g0.exe
python tools/test_corners.py build/g0-w64devkit/y1-g0.exe
python tools/test_integer.py build/g0-w64devkit/integer_driver.exe
```

`--cc` 或环境变量 `CC` 可以指定其他编译器；`--build-dir` 指定产物目录。显式指定编译器时建议同时指定目录，避免与正在使用的解释器互相覆盖。

```powershell
python tools/build.py --cc C:/Apps/w64devkit/bin/gcc.exe --build-dir build/g0-gcc
```

w64devkit 的 CMake 配置：

```powershell
$env:PATH = 'C:\Apps\w64devkit\bin;' + $env:PATH
cmake -S . -B build/cmake-w64devkit -G "MinGW Makefiles" -DCMAKE_C_COMPILER=C:/Apps/w64devkit/bin/gcc.exe -DCMAKE_MAKE_PROGRAM=C:/Apps/w64devkit/bin/mingw32-make.exe -DCMAKE_BUILD_TYPE=Release
cmake --build build/cmake-w64devkit --parallel 2
ctest --test-dir build/cmake-w64devkit --output-on-failure -j 2
```

### Visual Studio 2022 / MSVC x64

在 Visual Studio 的 **x64 Native Tools Command Prompt** 中运行以下命令。
先在 TinyCC 固定版本的 `win32` 目录中执行 `build-tcc.bat -c cl`，并准备 x64 版 `libffi-8.dll`。TinyCC 版本见 [g0x 构建说明](../g0x/README.md)。

```bat
cmake -S . -B build/msvc -G "NMake Makefiles" -DCMAKE_BUILD_TYPE=Release -DYY42_MSVC_TINYCC_DIR=C:/path/to/tinycc/win32 -DYY42_LIBFFI_SOURCE=C:/path/to/libffi-8.dll
cmake --build build/msvc
ctest --test-dir build/msvc --output-on-failure
build\msvc\g0\y1-g0c.exe -O2 examples/algorithms/classic/quick_sort.y1 -o build/quick-msvc.exe
```

`build/msvc/g0/` 包含 `y1-g0.exe`、`y1-g0c.exe` 和 `y1-g0x.exe`。省略 `YY42_MSVC_TINYCC_DIR` 时，只构建 g0、g0c 和原有 CMake 目标。g0c 从开发者命令行调用 `cl.exe`，并使用同目录的 MSVC SDK。g0x 的宿主和支持 DLL 由 MSVC 构建，脚本和生成的程序仍由 TinyCC 编译。

## Linux

在项目根目录运行，默认查找 `cc`、`gcc` 或 `clang`，输出 `build/g0/y1-g0`：

```sh
python3 tools/build.py
./build/g0/y1-g0 --version
python3 tools/test.py
python3 tools/test_corners.py
python3 tools/test_integer.py
python3 tools/test_repl.py
python3 tools/test_process.py
python3 tools/test_source_encoding.py
```

Linux 文件、目录、socket、进程及动态库装载使用 POSIX 接口。进程接口直接传递 argv，通过管道和 poll 同时处理输入、输出及错误流，不经过 shell 解释命令。源文件编码使用 iconv，普通 C ABI 使用 libffi 的本机 ABI。

```sh
cmake -S . -B build/cmake-linux -DCMAKE_BUILD_TYPE=Release
cmake --build build/cmake-linux --parallel 2
ctest --test-dir build/cmake-linux --output-on-failure -j 2
```

构建会按平台生成 `lib/sys/abi.y1` 和 `lib/libraries.conf`。Windows x64 的 `long` 为 32 位，Linux x64 的 `long` 为 64 位；不要直接混用两个平台的构建目录。

SCOS1B148 的工程目录为 `/data/codex/yy42/`；在本机 SSH 配置中对应 `RTASCOS1B148`：

```sh
ssh RTASCOS1B148 'cd /data/codex/yy42 && python3 tools/build.py'
```

## libffi 依赖

构建优先检查系统 `ffi.h`；没有系统开发头文件时，使用 `third_party/libffi/` 中的 x86-64 后备头文件。可显式选择：

```sh
python3 tools/build.py --ffi-headers system
python3 tools/build.py --ffi-headers bundled
```

系统开发包通常名为 `libffi-devel` 或 `libffi-dev`。运行时动态加载 Windows 的 `libffi-8.dll` 或 Linux 的 `libffi.so.8`，也可用 `YY42_LIBFFI` 指定路径。普通解释执行不要求加载它；调用普通 C 外部函数时需要它。

Linux arm64 使用该架构的系统 libffi 开发头文件。Python 构建可以用 `--ffi-headers system` 显式选择。CMake 按目标的 multiarch 目录查找头文件。

Windows 构建从编译器目录查找 libffi DLL，并可使用本机 LLVM-MinGW 目录中的 DLL。CMake 也允许通过 `YY42_LIBFFI_SOURCE` 指定要复制的运行库。

## 产物与测试

GitHub Actions 的 `toolchain` 工作流位于 [`.github/workflows/toolchain.yml`](../.github/workflows/toolchain.yml)，在 push、pull request 和手动触发时运行五组构建。

| 平台 | 构建入口 | 解释器运行库链接 | libffi 头文件 |
| --- | --- | --- | --- |
| Windows amd64 / Visual Studio 2022 MSVC | CMake + CTest | static | bundled |
| Linux x64 / Ubuntu GCC | `tools/build.py` | static | bundled |
| Linux x64 / Ubuntu GCC | CMake + CTest | shared | system |
| Linux arm64 / Ubuntu GCC | `tools/build.py` | static | system |
| Linux arm64 / Ubuntu GCC | CMake + CTest | shared | system |

Windows 使用 MSVC 编译宿主和运行库，并用 MSVC 链接 QBE 自举产物。MSYS2 提供 libffi、QBE 构建工具和用于汇编 QBE 输出的 GNU assembler。Linux x64 使用 `ubuntu-24.04`，Linux arm64 使用原生 `ubuntu-24.04-arm`。CMake 构建执行完整 CTest；Linux 的额外 shared 构建用于测试。

各平台都测试 g0x，并使用 QBE 自举原生 g1c 和 g1。自举检查两代 g1c 生成的 IL 一致，用第二代 g1c 构建并运行一个独立程序，并验证原生 g1 的 REPL。

Actions 每个平台上传一个 `toolchain-<平台>.tar.gz`，保留 14 天。解包根目录包含 `y1-g0`、`y1-g0x`、`y1-g1`、运行资源和 `license/` 下的 TinyCC/libtcc 与 libffi 许可证。Windows 可执行文件使用 `.exe` 后缀。g0c、g1c、QBE、GNU `as`、原生编译用静态运行库、测试程序和报告留在 CI 工作区。

每个构建目录保存自己的执行文件、运行库、标准模块、编译选项和 `generation.json`。`integer_driver`、`builtin_registry_test` 和 `y1_native_fixture` 是测试产物。构建使用 `-std=c11 -pedantic-errors`；`--debug` 开启调试信息。

同时生成 `y1-g0c`、`liby1_native.a`、私有头文件和 `compiler.path`。编译器使用同目录 SDK，不链接前端到生成程序。用独立目录切换 GCC 和 Clang，可以保证运行库、头文件和工具链匹配。

构建脚本先将两个可执行文件链接到各自的候选文件，再发布到标准文件名。Windows 上若进程占用目标文件，脚本会短暂重试；仍无法替换时会报告候选文件路径。需要保留运行中的进程时，可用 `--build-dir` 生成独立产物。

```powershell
build/g0/y1-g0c.exe -O2 examples/algorithms/classic/quick_sort.y1 -o build/quick.exe
build/quick.exe
python tools/test_compiler_modes.py build/g0/y1-g0c.exe
python tools/test_compiler.py build/g0/y1-g0c.exe --all --corners --modes 2 --jobs 3
```

仅生成 C 使用 `--emit-c`，保留编译中间文件使用 `--keep-c`，其余选项及 SDK 边界见 [C11 编译器](C11-COMPILER.md)。

测试报告分别记录在运行所在工程的 `build/reports/`。不同工具链的回归与边界报告可使用测试脚本的 `--report` 参数指定独立文件。

## 公共运行库

构建同时生成 `liby1_core.a`、`liby1_runtime.a` 和动态运行库（Windows 为 `y1_runtime.dll` 与导入库，Linux 为 `liby1_runtime.so`）。默认解释器静态链接公共运行库，不需要随 exe 部署 runtime DLL。扩展可以通过宿主的 ABI 函数表使用相同上下文。

动态链接解释器使用独立目录：

```powershell
python tools/build.py --runtime-linkage shared --build-dir build/g0-shared
python tools/test_runtime.py build/g0-shared
```

CMake 对应选项为 `-DY1_RUNTIME_LINKAGE=shared`，缺省 `static`。CTest 包含 `runtime_static`、`runtime_shared`、`runtime_std_static`、`runtime_std_shared` 四项独立客户端测试，以及生成的宿主函数表检查。Python 构建自动执行两种公共库链接测试。接口和服务范围见 [公共运行库](RUNTIME.md)。
