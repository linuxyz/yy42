# 实现文档

| 内容 | 文档 |
| --- | --- |
| g0、g0c、g0x、g1、g1c 的入口、backend、runtime 与自举 | [Y1 工具链总览](TOOLCHAIN-OVERVIEW.md) |
| 编译错误和警告的稳定编号 | [编译诊断编号](DIAGNOSTICS.md) |
| 编辑器实时诊断与未保存文件检查 | [Y1 语言服务器](LSP.md) |
| g0 构建、执行与范围 | [g0 README](../g0/README.md) |
| g0 存储与执行机制 | [实现说明](IMPLEMENTATION.md) |
| g1 解释器与 QBE 编译器 | [g1 README](../g1/README.md)、[架构](../g1/ARCHITECTURE.md) |
| Windows 与 Linux 构建 | [构建说明](BUILDING.md)、[C11 工具链](C11-TOOLCHAINS.md) |
| C11 输出与语义验证 | [编译器](C11-COMPILER.md)、[验证边界](C11-REVIEW.md) |
| 公共运行库与内建扩展 | [运行库](RUNTIME.md)、[增加内建](ADDING_BUILTINS.md)、[签名清单](BUILTINS.md) |
| 示例与边界测试 | [示例](../examples/README.md)、[测试说明](../tests/corners/README.md) |

语言定义见 [Y0](../NFR-Y0.md)、[Y1](../NFR-Y1.md)，紧凑编码规则见 [AGENTS-y1.md](../AGENTS-y1.md)。当前实现的能力边界以各实现 README 为准。

开发记录、阶段测量与参考实现集中在 [reference](reference/README.md)，不作为当前接口或构建说明。
