" Vim syntax file
" Language: CRustScript (CRS1-CRS5)
" Compatible with Vim 8+ and Neovim; no tree-sitter required.

if exists("b:current_syntax")
  finish
endif

syn case match

" Strings, escapes and character literals
syn match crustscriptEscape /\\./ contained
syn region crustscriptString start=+"+ skip=+\\\\\|\\"+ end=+"+ contains=crustscriptEscape,@Spell
syn region crustscriptChar start=+'+ skip=+\\\\\|\\'+ end=+'+ contains=crustscriptEscape

" Numbers: integers, decimals and exponent forms
syn match crustscriptNumber /\<\d\+\%(\.\d\+\)\?\%([eE][+-]\?\d\+\)\?/

" Keywords and reserved/constant values
syn keyword crustscriptKeyword let mut return if else while match
syn keyword crustscriptBoolean true false
syn keyword crustscriptConstant Some None Ok Err
syn keyword crustscriptType bool i32 f64 String char Element Vec Map Option Result Iterator Rng Range
syn keyword crustscriptBuiltin str set_timeout set_interval clear_timer document rand

" Macro, function/method names and wildcard patterns
syn match crustscriptMacro /\<vec\ze!/
syn match crustscriptFunctionCall /\<\h\w*\ze\s*(\s*/
syn match crustscriptMethod /\.\zs\h\w*/
syn match crustscriptFnKeyword /\<fn\>/ nextgroup=crustscriptFunction skipwhite
syn match crustscriptFunction /\h\w*/ contained
syn match crustscriptWildcard /\%([A-Za-z0-9_]\)\@<!_\%([A-Za-z0-9_]\)\@!/

" Operators and delimiters
syn match crustscriptDelimiter /[()\[\]{},;]/
syn match crustscriptDelimiter /\%(::\)\@!:/
syn match crustscriptOperator #==\|!=\|<=\|>=\|&&\|||\|=>\|->\|::\|\.\.=\|\.\.\|[+\-*/%<>=!|]#

" Comments (after operators so // and /* win at column start)
syn keyword crustscriptTodo contained TODO FIXME XXX BUG HACK NOTE
syn match crustscriptLineComment #//.*$# contains=crustscriptTodo,@Spell
syn region crustscriptBlockComment start=#/\*# end=#\*/# contains=crustscriptTodo,@Spell

" Keep block comments/strings correct even when scrolling into the middle
syn sync fromstart

" Highlight links use standard groups so existing colorschemes apply
hi def link crustscriptTodo Todo
hi def link crustscriptLineComment Comment
hi def link crustscriptBlockComment Comment
hi def link crustscriptString String
hi def link crustscriptChar Character
hi def link crustscriptEscape SpecialChar
hi def link crustscriptNumber Number
hi def link crustscriptKeyword Keyword
hi def link crustscriptFnKeyword Keyword
hi def link crustscriptBoolean Boolean
hi def link crustscriptConstant Constant
hi def link crustscriptType Type
hi def link crustscriptBuiltin Function
hi def link crustscriptMacro Macro
hi def link crustscriptFunction Function
hi def link crustscriptFunctionCall Function
hi def link crustscriptMethod Function
hi def link crustscriptWildcard Special
hi def link crustscriptOperator Operator
hi def link crustscriptDelimiter Delimiter

let b:current_syntax = "crustscript"
