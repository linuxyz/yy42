" Vim syntax file for YY42 Y1 (including the Y0 base language).
" Install this directory as a Vim/Neovim runtime or package.
if exists('b:current_syntax')
  finish
endif
scriptencoding utf-8
let s:save_cpo = &cpo
set cpo&vim

syntax case match
syntax keyword y1Type bool char str
syntax keyword y1Type i8 i16 i32 i64 i128 i256 u8 u16 u32 u64 u128 u256 f32 f64
syntax keyword y1Structure struct class using nextgroup=y1TypeName skipwhite
syntax keyword y1Keyword fn return new this sizeof
syntax keyword y1StorageClass const
syntax keyword y1Conditional if else switch case default
syntax keyword y1Repeat while for
syntax keyword y1Statement break continue
syntax keyword y1Include import as extern
syntax keyword y1Boolean true false
syntax keyword y1Constant nil
syntax keyword y1Reserved and async await box enum from goto impl let match mut or
syntax keyword y1Reserved pointer ptr pub ref self Self trait union var void where yield

" Calls and declarations include Unicode identifiers according to Vim's iskeyword.
syntax match y1Function /\<\k\+\ze\s*[(（]/
syntax match y1TypeName /\k\+/ contained
syntax match y1Builtin /\<cstr\>\ze\s*[(（]/
runtime! syntax/y1_builtins.vim
syntax match y1Property /\%([.．]\s*\)\@<=len\>/
syntax match y1Placeholder /\<_\>/
syntax match y1Placeholder /\%(\k\)\@<!＿\%(\k\)\@!/

" Fullwidth equivalents may be mixed with ASCII syntax outside literals/comments.
syntax match y1Operator /[-+*\/%=&|^~!<>?:＋－＊／％＝＆｜＾～！＜＞？：]\+/
syntax match y1Delimiter /[()\[\]{},;.（）［］【】｛｝，；．]/
syntax match y1ParameterError /[$＄]\%(0[0-9]\+\|[*＊]\)/
syntax match y1Parameter /[$＄]\%(0\|[1-9][0-9]*\)\%([0-9]\)\@!/
syntax match y1Parameter /[$＄][#＃]/

" Digits may be separated by a single underscore. Signs are operators.
syntax match y1Number /\<0[xX][0-9a-fA-F]\%(_\?[0-9a-fA-F]\)*\>/
syntax match y1Number /\<0[bB][01]\%(_\?[01]\)*\>/
syntax match y1Number /\<[0-9]\%(_\?[0-9]\)*\>/
syntax match y1Float /\<[0-9]\%(_\?[0-9]\)*\%(\.[0-9]\%(_\?[0-9]\)*\)\?\%([eE][-+]\?[0-9]\%(_\?[0-9]\)*\)\%(f32\|f64\)\?\>/
syntax match y1Float /\<[0-9]\%(_\?[0-9]\)*\.[0-9]\%(_\?[0-9]\)*\%(f32\|f64\)\?\>/
syntax match y1Float /\<[0-9]\%(_\?[0-9]\)*\%(f32\|f64\)\>/

syntax match y1EscapeError /\\./ contained
syntax match y1Escape /\\[nrt0\\'"]/ contained
syntax match y1Escape /\\u{[0-9a-fA-F]\{1,6}}/ contained
syntax region y1String start=+"+ skip=+\\\\\|\\"+ end=+"+ oneline contains=y1EscapeError,y1Escape,@Spell
syntax region y1String start=+＂+ skip=+\\\\+ end=+＂+ oneline contains=y1EscapeError,y1Escape,@Spell
syntax region y1String start=+“+ skip=+\\\\+ end=+”+ oneline contains=y1EscapeError,y1Escape,@Spell
syntax region y1Character start=+'+ skip=+\\\\\|\\'+ end=+'+ oneline contains=y1EscapeError,y1Escape
syntax region y1Character start=+＇+ skip=+\\\\+ end=+＇+ oneline contains=y1EscapeError,y1Escape
syntax region y1Character start=+‘+ skip=+\\\\+ end=+’+ oneline contains=y1EscapeError,y1Escape

syntax keyword y1Todo TODO FIXME XXX NOTE contained
syntax match y1Comment +[/／][/／].*$+ contains=y1Todo,@Spell
syntax match y1Comment /^\s*\zs[#＃].*$/ contains=y1Todo,@Spell
syntax region y1Comment start=+[/／][*＊]+ end=+[*＊][/／]+ contains=y1Todo,@Spell
syntax match y1Shebang /\%1l^#!.*$/
syntax sync minlines=50

highlight default link y1Type Type
highlight default link y1TypeName Type
highlight default link y1Structure Structure
highlight default link y1Keyword Keyword
highlight default link y1StorageClass StorageClass
highlight default link y1Conditional Conditional
highlight default link y1Repeat Repeat
highlight default link y1Statement Statement
highlight default link y1Include Include
highlight default link y1Boolean Boolean
highlight default link y1Constant Constant
highlight default link y1Reserved Error
highlight default link y1Function Function
highlight default link y1Builtin Function
highlight default link y1Property Identifier
highlight default link y1Placeholder Special
highlight default link y1Operator Operator
highlight default link y1Delimiter Delimiter
highlight default link y1Parameter Special
highlight default link y1ParameterError Error
highlight default link y1Number Number
highlight default link y1Float Float
highlight default link y1String String
highlight default link y1Character Character
highlight default link y1Escape SpecialChar
highlight default link y1EscapeError Error
highlight default link y1Comment Comment
highlight default link y1Shebang PreProc
highlight default link y1Todo Todo

let b:current_syntax = 'y1'
let &cpo = s:save_cpo
unlet s:save_cpo
