# YY42 LSP 演示

从仓库根目录运行。演示使用 `build/g0/y1-lsp`；如果还没有构建，执行 `python tools/build.py`。

## VS Code

```powershell
code --new-window "--extensionDevelopmentPath=$((Resolve-Path editors/vscode).Path)" editors/lsp-demo editors/lsp-demo/app.y1 editors/lsp-demo/data.y1
```

这个命令在扩展开发窗口加载项目内的本地扩展，并排打开两个文件和 **Problems** 面板。也可以用命令面板的 `YY42: Open LSP Demo` 恢复演示布局。

## Neovim

```powershell
& 'C:\Apps\nvim\bin\nvim.exe' -u editors/neovim/demo.lua -O editors/lsp-demo/app.y1 editors/lsp-demo/data.y1
```

Neovim 在行内显示诊断。也可以用 `:lua vim.diagnostic.open_float()` 查看光标所在行的诊断。

## 演示步骤

1. `app.y1` 中的 `update(data.items)` 报 `E0122`。形参要求可写的变长数组，而 `data.y1` 将 `items` 声明为 `const`。
2. 在 `data.y1` 里删掉开头的 `const `，先保留为未保存的编辑。切回 `app.y1` 时，诊断消失。
3. 撤销编辑后，`E0122` 再次出现。
