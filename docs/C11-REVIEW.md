# C11 语义验证

本页定义 C11 后端的验证边界；代码生成、优化策略及选项见 [C11 编译器](C11-COMPILER.md)。测试通过解释执行、检查阶段和独立 native 程序的结果及诊断验证语言语义。

| 边界 | 验证要求 |
| --- | --- |
| 求值顺序 | 从左到右求值；先定位全部赋值目标，再求右值；错误前效果保持可观察 |
| 位置返回 | 保留槽、数组区域和只读约束；重复目标、失效位置及写回前检查符合规则 |
| 参数与结果 | 缺省实参使用定义环境；多返回值和复合值复制不受后续求值修改 |
| 数组 | 保留值复制、视图别名、形状、负下标、越界与改长失效规则 |
| 对象与资源 | 类身份、方法接收者、析构及外部资源释放符合语言规则 |
| 模块 | 每个源文件独立输出，符号映射无歧义，导入按执行位置初始化且只执行一次 |
| 数值优化 | 类型化代码保留相应检查、有限浮点、短路及部分写入行为 |
| 部署 | 生成程序独立运行，不装载源码或 AST；运行库与生成代码 ABI 匹配 |

私有 AOT 支持 ABI 为 9，公共运行库 ABI 为 1。生成代码、私有 SDK 与公共运行库应来自相容构建；测试包含不匹配时的拒绝行为。

```powershell
python tools/test_compiler_modes.py
python tools/test_compiler_modules.py
python tools/test_compiler_deployment.py
python tools/test_compiler_optimization.py
python tools/test_compiler_typed.py
python tools/test_compiler.py --all --corners --modes 2
```

模式测试检查默认检查集、显式恢复检查、浮点策略及动态运行库。语义测试包含编译阶段拒绝、运行错误和正常结果；安全检查相关错误用例按所选模式筛选。报告保存在 `build/reports/`，结果以对应源码和执行文件哈希为准。
