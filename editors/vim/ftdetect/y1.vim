" Both language levels share Y1 syntax highlighting.
augroup yy42_filetype
  autocmd!
  autocmd BufRead,BufNewFile *.y0,*.y1 setfiletype y1
augroup END
