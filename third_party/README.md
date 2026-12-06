# 第三方文件

当前仅保存 libffi 的后备开发头文件及许可证，供 g0 的普通 C ABI 调用使用；没有保存 libffi 的完整源码或运行库二进制。

- `libffi/ffi.h`：配置后的公共接口头文件。
- `libffi/ffitarget.h`：x86-64 ABI 定义，区分 Windows 与 Linux。
- `libffi/LICENSE`：分发这些文件所需的许可证。

构建优先使用系统开发头文件；系统没有提供时使用这里的文件。当前 SCOS1B148 有 `libffi.so.8` 运行库，但没有开发头文件，因此仍需要这些后备文件。

若所有构建环境都安装系统开发包，并强制使用 `--ffi-headers system`，即可移除后备头文件依赖。运行库依赖仍由普通 C 外部调用决定。
