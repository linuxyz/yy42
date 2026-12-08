# C11 工具链配置

g0 及其 C11 输出支持 Windows x86-64 和 Linux x86-64。构建选项见 [构建说明](BUILDING.md)，代码生成选项见 [C11 编译器](C11-COMPILER.md)。

| 平台／工具链 | 选择方式 | 默认产物目录 |
| --- | --- | --- |
| Windows LLVM-MinGW | `python tools/build.py` | `build/g0/` |
| Windows w64devkit GCC | `python tools/build.py --toolchain w64devkit` | `build/g0-w64devkit/` |
| Linux C11 工具链 | `python3 tools/build.py` | `build/g0/` |

Windows 默认编译器为 `C:/DevHome/.tools/llvm-mingw/bin/clang.exe`，w64devkit 编译器为 `C:/Apps/w64devkit/bin/gcc.exe`。`--cc` 或 `CC` 可指定其他编译器，`--build-dir` 可指定独立目录。w64devkit 仅在显式选择时构建。

`y1-g0c` 按 `--cc`、`CC`、SDK 的 `compiler.path`、`cc` 的顺序选择 C 编译器。生成程序应链接与其平台、ABI 和工具链相容的 SDK。公共运行库默认静态链接；动态链接时部署对应 DLL/SO，普通 C ABI 外部调用按需使用 libffi。

比较工具链时使用各自完整构建的 SDK，并校验生成程序输出、检查模式和依赖。测量脚本：

```powershell
python tools/bench_c_toolchains.py --n 8 --repeats 5
```

报告记录具体编译器、选项、文件体积、导入依赖和运行结果。系统提供的 DLL 与需要随程序部署的 DLL 应分别识别；导入条目数量不能直接表示部署体积。
