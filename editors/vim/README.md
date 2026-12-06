# Y1 Vim 语法高亮

`syntax/y1.vim` 支持 Y1 及其 Y0 基础语法：关键字、内建类型、函数调用、内建函数、数值、字符串与字符、转义、注释、`$0` / `$n` / `$#`、排版引号及全角语法符号。颜色沿用当前配色方案。后续语言层的保留字和明显非法的转义会标为错误。

将此目录中的 `syntax` 和 `ftdetect` 文件夹复制到 Vim 用户配置目录：Windows 通常为 `~/vimfiles/`，Linux/macOS 为 `~/.vim/`。Neovim 的目录可用 `:echo stdpath('config')` 查看。也可以把整个 `editors/vim` 目录作为 Vim package 安装到 `pack/yy42/start/y1/`。

在 vimrc 中启用：

```vim
filetype on
syntax enable
```

打开 `.y1` 或 `.y0` 文件会自动使用 `y1` 文件类型。临时使用可以在 Vim 中执行（替换为仓库实际路径）：

```vim
set runtimepath^=C:/path/to/yy42/editors/vim
filetype on
syntax enable
setfiletype y1
```

语法高亮按词法识别；类型检查、Unicode 字符合法性和字符串函数的索引语义由解释器检查。

在仓库根目录运行加载和高亮断言：

```sh
vim -Nu NONE -n -es -S tests/vim/syntax.vim
```

通过时退出状态为 0，结果写入 `build/vim-test-results.txt`；断言失败写入 `build/vim-test-errors.txt`。
