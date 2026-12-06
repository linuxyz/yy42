# Y1 示例

示例使用根目录 NFR 定义的语法，由默认的 C11 g0 执行：

```powershell
python tools/build.py
build/g0/y1-g0.exe examples/language/array_views.y1
build/g0/y1-g0.exe examples/algorithms/classic/quick_sort.y1
python tools/test.py --filter examples/
```

`language/` 展示整数后缀、数字分隔符、十六进制浮点、原始与排版引号字符串、数组视图、函数值只读参数、方法接收者和文件字节接口。

`algorithms/` 包含 173 个算法，每个文件有独立实现和结果断言。`classic/` 覆盖常见排序、查找、字符串、图、树、动态规划、贪心、数论、组合及几何算法；`std17/` 实现适用于 Y1 的 C++17 标准算法和数值算法。`manifest.json` 记录名称、文件和适配说明。

数组形参按实际操作选择：只读输入使用 `const T[]`；只改写元素使用 `T[]`；需要改变外层长度时使用 `T[*]`。内部工作数组及返回值使用具体的可存放数组类型。排序视图可绑定定长或变长数组，调用者可在调用前后通过自身的变长类型改变长度。

算法源码由以下命令生成。模板和形参能力分析都位于 `tools/`，修改后须同步生成，避免下次生成覆盖样例调整：

```powershell
python tools/generate_algorithms.py
```

`compiler/qbe_native.y1` 是需要 QBE 和 C 工具链的原生调用链示例，使用方式写在文件开头；它不属于直接运行的算法和语言样例测试集。
