# Y0/Y1 语法与语义边界测试

每个源文件对应一个独立测试程序。`.y0` 文件分别以 `.y0` 和 `.y1` 扩展名运行，验证两个语言层级的共同能力；`.y1` 文件只验证 Y1。元数据 `levels` 可限制语言层级。

```powershell
python tools/generate_corner_cases.py --check
python tools/test_corners.py
python tools/test_corners.py --level y0
python tools/test_corners.py --filter views/
```

测试目录按数字词法、整数后缀、浮点舍入、原始字符串、数组视图、函数类型、条件表达式、方法接收者、赋值顺序、switch 标签及系统接口组织。生成用例在 `tools/generate_corner_cases.py` 中维护，`--check` 校验其源文件内容。C11 代码生成、数值执行、直接字段、位置返回和存储专项目录允许独立维护测试文件；新增程序仍需提供阶段元数据并参加同一测试入口。

源文件第二行的 JSON 元数据定义预期阶段：

| `phase` | 预期行为 |
| --- | --- |
| `run` | `--check` 成功，随后运行成功，输出与 `stdout` 一致（缺省为 `ok\n`） |
| `compile` | `--check` 返回 1，包含错误诊断，没有标准输出 |
| `runtime` | `--check` 成功，运行输出执行标记（缺省为 `before\n`），再返回 1 并报告错误 |

运行期错误测试必须先通过检查，避免把语法错误当成预期结果。一般功能测试比较输出时统一换行；`raw_stdout: true` 按实际 UTF-8 输出比较，专门验证标准流字节及换行规则。`warning: true` 要求存在警告。每个进程均有超时限制，并在独立工作目录执行。

报告写入 `build/reports/corner-tests.json`，保存执行文件哈希、每个源程序哈希、检查与运行阶段的退出码、标准输出、诊断和耗时。测试失败即返回非零，不把未实现的语言能力标为预期通过。通过的拒绝测试只说明该程序被拒绝，不能单独证明对应能力完整；应结合相应成功用例判断。

`YY42_CORNER_CHILD` 由测试驱动设置为被测解释器的绝对路径，用于系统进程接口测试。文件和 socket 测试分别使用临时工作目录和本地 socket 对。

测试结果以 JSON 报告中的执行文件哈希、阶段观察和统计为准。数组视图整块写入同时验证同形状写入及形状不匹配报错，确保写入不会改变原数组长度。
