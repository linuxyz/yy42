set nocompatible
set encoding=utf-8
set nomore
let s:root = fnamemodify(expand('<sfile>:p'), ':h:h:h')
call mkdir(s:root . '/build', 'p')
execute 'set runtimepath^=' . fnameescape(s:root . '/editors/vim')
filetype on
syntax enable
new highlighting.y1
call assert_equal('y1', &filetype)
call setline(1, [
      \ 'fn sum(const i32[] values) i32 { return values.len; }',
      \ 'str 文本 = “中😀\n\u{201D}\q”; // TODO: comment',
      \ 'char letter = ‘中’; str other = ＂text＂;',
      \ 'out(substr(文本, 0, 1)); i32 n = $#; str arg = ＄12;',
      \ 'i32【3】 a ＝ 【0xF_F，0b10_01，1_000】；',
      \ 'f64 x = 1.25e-2f64; f32 y = 3f32;',
      \ '# whole line comment',
      \ 'i32 n = 1; # invalid inline hash',
      \ '／＊ block comment',
      \ 'class ignored ＊／ class Example {};',
      \ 'str s = "class // # ＋＝ \\"; i32 after;',
      \ 'str bad = $01; str invalid = $*;',
      \ 'class Widget {}; using Alias = i32;',
      \ 'let reserved; str raw = ''\0'';',
      \ 'str a = "x"; str b = "y";',
      \ 'str multiline = "unterminated',
      \ 'fn after_error() {}',
      \ 'str s = “ASCII " inside”; char c = ＇＇;',
      \ '_ = 1; i32 _count = 0; ＿ = 2;',
      \ 'str s = "escaped \" quote"; i32 end;'
      \ ])
syntax sync fromstart
function! s:expect(line, text, group) abort
  let col = stridx(getline(a:line), a:text) + 1
  call assert_true(col > 0, 'missing test text: ' . a:text)
  call assert_equal(a:group, synIDattr(synID(a:line, col, 1), 'name'),
        \ printf('line %d text %s', a:line, a:text))
endfunction
call s:expect(1, 'fn', 'y1Keyword')
call s:expect(1, 'sum', 'y1Function')
call s:expect(1, 'const', 'y1StorageClass')
call s:expect(1, 'i32', 'y1Type')
call s:expect(1, 'len', 'y1Property')
call s:expect(2, '中', 'y1String')
call s:expect(2, '\n', 'y1Escape')
call s:expect(2, '\u{201D}', 'y1Escape')
call s:expect(2, '\q', 'y1EscapeError')
call s:expect(2, 'TODO', 'y1Todo')
call s:expect(3, '中', 'y1Character')
call s:expect(3, 'text', 'y1String')
call s:expect(4, 'out', 'y1Builtin')
call s:expect(4, 'substr', 'y1Builtin')
call s:expect(4, '$#', 'y1Parameter')
call s:expect(4, '＄12', 'y1Parameter')
call s:expect(5, '【', 'y1Delimiter')
call s:expect(5, '＝', 'y1Operator')
call s:expect(5, '0xF_F', 'y1Number')
call s:expect(5, '0b10_01', 'y1Number')
call s:expect(5, '1_000', 'y1Number')
call s:expect(6, '1.25e-2f64', 'y1Float')
call s:expect(6, '3f32', 'y1Float')
call s:expect(7, '#', 'y1Comment')
call s:expect(8, '#', '')
call s:expect(9, 'block', 'y1Comment')
call s:expect(10, 'ignored', 'y1Comment')
call s:expect(10, 'Example', 'y1TypeName')
call s:expect(11, 'class', 'y1String')
call s:expect(11, 'after', '')
call s:expect(12, '$01', 'y1ParameterError')
call s:expect(12, '$*', 'y1ParameterError')
call s:expect(13, 'Widget', 'y1TypeName')
call s:expect(13, 'Alias', 'y1TypeName')
call s:expect(14, 'let', 'y1Reserved')
call s:expect(14, '\0', 'y1Escape')
call s:expect(15, '"x"', 'y1String')
call s:expect(15, '"y"', 'y1String')
call s:expect(17, 'fn', 'y1Keyword')
call s:expect(18, 'ASCII', 'y1String')
call s:expect(18, '＇', 'y1Character')
call s:expect(19, '_ =', 'y1Placeholder')
call s:expect(19, '_count', '')
call s:expect(19, '＿', 'y1Placeholder')
call s:expect(20, 'quote', 'y1String')
call s:expect(20, 'end', '')
bwipeout!
new highlighting.y0
call assert_equal('y1', &filetype)
if !empty(v:errors)
  call writefile(v:errors, s:root . '/build/vim-test-errors.txt')
  cquit 1
endif
call writefile(['Vim syntax assertions passed'], s:root . '/build/vim-test-results.txt')
qa!
