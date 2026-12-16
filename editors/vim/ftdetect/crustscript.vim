" VSR1: detect CRustScript files by extension.
augroup crustscript_filetype
  autocmd!
  autocmd BufRead,BufNewFile *.crs setfiletype crustscript
augroup END
