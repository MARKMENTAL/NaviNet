# CRustScript editor support (VSR1)

Shared Vimscript runtime files for CRustScript, compatible with **Vim 8+** and
**Neovim**. No tree-sitter grammar is required.

- Filetype: `crustscript`
- Extension: `*.crs`
- Files:
  - `vim/ftdetect/crustscript.vim` — detects `.crs` files as `crustscript`.
  - `vim/ftplugin/crustscript.vim` — sets `commentstring`/`comments` for the language.
  - `vim/syntax/crustscript.vim` — syntax highlighting for comments, strings,
    chars, numbers, keywords, types, constants, builtins, functions/methods,
    `vec!`, ranges, operators and delimiters.

## Install — Vim

Add the shared runtime directory to `runtimepath` in your `~/.vimrc`:

```vim
set runtimepath+=/path/to/NaviNet/editors/vim
syntax on
filetype plugin on
```

Or copy/symlink the `ftdetect/`, `ftplugin/`, and `syntax/` directories into
`~/.vim/`.

## Install — Neovim

Add the shared runtime directory to `runtimepath` in `init.vim`:

```vim
set runtimepath+=/path/to/NaviNet/editors/vim
```

or in `init.lua`:

```lua
vim.opt.runtimepath:append("/path/to/NaviNet/editors/vim")
```

Or copy/symlink `ftdetect/`, `ftplugin/`, and `syntax/` into
`~/.config/nvim/`. Neovim loads standard Vim runtime files, so the same
definitions work in both editors.

## Quick check

```sh
nvim --headless -u NONE -N \
  --cmd 'set rtp^=/path/to/NaviNet/editors/vim' \
  -c 'syntax on' -c 'filetype plugin on' \
  -c 'edit tests/fixtures/gt_text_race.crs' \
  -c 'set ft?' -c 'qa!'
```

The filetype should report `filetype=crustscript`. See
[`docs/CRUSTSCRIPT.md`](../docs/CRUSTSCRIPT.md) for the full language syntax
reference.
