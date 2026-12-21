# NaviNet

<p align="center">
  <img src="docs/logo.png" alt="NaviNet Sunset Brass logo" width="220">
</p>

<p align="center">
  <em>Sunset Brass — NaviNet launcher emblem</em>
</p>

<p align="center">
  <strong>A Pocket PC / Opera Mini–spirited web browser for the static, retro web — built from scratch in pure C for the Miyoo Mini Plus (OnionOS 4.4 / Red Onion 4.6).</strong>
</p>

NaviNet renders lightweight HTML 3.2 pages directly on the handheld: tables, images, forms, links, bookmarks and a generated start page. No JavaScript, no modern CSS engine, no proxy, no telemetry, no SDL.

| Start page | Themes & Nerd Fonts |
|:---:|:---:|
| ![NaviNet start page](docs/screenshots/start.png) | ![Themes and Nerd Fonts](docs/screenshots/themes-fonts.png) |

![Retro page rendered on device](docs/screenshots/retro-page.png)

## What NaviNet is

NaviNet fills the handheld gap for reading the *static* web on a Miyoo Mini Plus: retro sites, simple wikis and documentation, LAN pages, and static HTML forms such as TTRPG character/stat sheets. It fetches HTTP/HTTPS directly on-device and keeps the display model deliberately small and readable — closer to Pocket Internet Explorer / NetFront / Opera Mini than a modern browser.

**Great for:**

- Retro HTML 3.2 sites and personal homepages
- Static HTML TTRPG character/stat sheets with tables and simple GET/POST forms
- Readable text pages, documentation, wikis and LAN-hosted pages
- Bookmarking a small set of go-to pages
- Offline reference pages stored on the SD card

**Not for:**

- JavaScript-heavy web apps (Google Sheets, D&D Beyond, Roll20, etc.)
- File uploads, JavaScript-driven logins, in-browser PDF/video playback or multipart forms
- Modern CSS layouts, SVG-heavy pages or general emoji/CJK text

## Install on Miyoo Mini Plus

NaviNet is an OnionOS app folder.

1. Get the release zip (`NaviNet-<version>.zip`, or build it with `make dist`).
2. Extract it so the app files are directly inside `/mnt/SDCARD/App/NaviNet/`:
   `config.json`, `launch.sh`, `icon.png`, `navinet`, `res/`, `licenses/`, `data/`.
   When upgrading, keep your existing `data/` folder.
3. Insert the SD card, boot OnionOS or Red Onion, and open **Apps → NaviNet**.
4. The built-in start page opens. Press **Y** to type an address, or point at a link and press **A**.

NaviNet keeps settings, bookmarks, screenshots and logs under `NaviNet/data/`. Downloads go to `/mnt/SDCARD/NaviNetDownloads/`, and offline pages live in `/mnt/SDCARD/NaviNetPages/` (created on launch). `SELECT + MENU` quits back to OnionOS.

## Features

- **Retro HTML rendering** — direct-to-arena HTML 3.2 tokenizer/parser (no vendored parser), headings, paragraphs, lists, preformatted text, rules, centered blocks, colors, links, `<base>`, inline styles and images. Terminal-style `<div class="terminal">` panels render as theme-aware Motif windows with a title bar and decorative minimize/maximize/close controls.
- **Tables** — colspan/rowspan, captions, borders, cell spacing and padding, alignment, backgrounds, width attributes and nested tables.
- **Images** — streaming bounded PNG, JPEG, GIF (including animated GIFs with disposal/transparency/loops) and BMP decoding with inline screen-sized and viewer 1.5 MP pixel caps that preserve natural dimensions for layout and zoom; scaling, borders, floats, alt fallback and an images on/off setting; direct image URLs open a zoomable, pannable viewer.
- **Forms** — text, password, textarea, checkbox, radio, select, submit, reset, button and image controls, edited with the on-screen keyboard; GET and POST submission.
- **HTTPS and networking** — HTTP/1.1 with redirects, chunked transfers, TLS 1.2/1.3, a bundled CA store, and a small in-memory session cookie jar.
- **Responsive loading** — network page/script/image fetches and downloads run cooperatively on stackless tasks, so input, timers, scrolling and rendering stay responsive; `SELECT + START` stops loading or cancels a download.
- **File downloads** — large responses stream to `/mnt/SDCARD/NaviNetDownloads`; `SELECT + Y` saves the current page or image under the pointer.
- **Offline device pages** — browse local HTML, text, directories and images under `navinet://pages/...` from `/mnt/SDCARD/NaviNetPages`, including local images and external `.crs` scripts.
- **Bookmarks and start page** — `SELECT + A` toggles a bookmark; the generated start page offers search, bookmarks, quick links, settings and themes.
- **Handheld controls** — gamepad pointer, smooth scrolling, quick top/bottom jumps, on-screen keyboard and on-page find with highlighting.
- **Themes and fonts** — 39 terminal-style color themes plus Default, four bitmap font families, and Compact / Normal / Large text sizes, applied to both page and browser chrome.
- **CRustScript scripting** — built-in statically typed scripting for DOM updates, events, timers, collections and random simulation. See [CRustScript](#crustscript).
- **Lightweight by design** — pure C11, no JavaScript engine, no SDL, no proxy or telemetry, statically linked dependencies and checked memory management.

## CRustScript

CRustScript is NaviNet's built-in browser scripting language: a compact, statically typed, Rust-inspired language made for handheld pages rather than a full JavaScript engine. Scripts can be embedded in a page or loaded from external `.crs` files:

```html
<script type="text/crustscript" src="app.crs"></script>
```

Inside a script, `document` is the page. Elements can be queried, updated, and given event handlers:

```rust
let status = document.get_element_by_id("status");
let roll = document.get_element_by_id("roll");

roll.on("click", || {
    let mut rng = rand::rng();
    let n = rng.random_range(1..=6);
    status.set_text("Rolled " + str(n));
});
```

CRustScript covers:

- **Bindings and functions** — `let`, `let mut`/`mut`, inferred or explicit types, `fn`, first-class closures with captured mutable state.
- **Values and collections** — `bool`, `i32`, `f64`, `String`, `char`, arrays, tuples, `Vec<T>`, `Map<K, V>`, `Option<T>`, `Result<T, E>`, lazy iterators and exhaustive `match`.
- **Page control** — `document.write`, `get_element_by_id`, `create_element`, element text/attributes/visibility/children, and synchronous DOM events (`click`, `change`, `submit`, `focus`, `blur`, `mouseover`, `mouseout`, `load`).
- **Timers and randomness** — `set_timeout`, `set_interval`, `clear_timer`, and `rand::rng()` with `random_range`, `random` and `random_bool`.
- **Tooling** — the built-in **CRustScript Playground** (`navinet://playground`) has editable samples, console output and diagnostics; Vim/Neovim highlighting lives in `editors/vim/`.

Try the standalone **GT Text Cup** demo: [`tests/fixtures/gt_text_race.html`](tests/fixtures/gt_text_race.html) and [`gt_text_race.crs`](tests/fixtures/gt_text_race.crs) simulate a 5-car, 5-lap Gran Turismo-style text race using timers and `rand::rng()` — copy both files to `/mnt/SDCARD/NaviNetPages/` and open `navinet://pages/gt_text_race.html`.

CRustScript is deliberately small: user-defined structs/enums, user generics, traits, string formatting and JavaScript interoperability are not implemented yet. See [`docs/CRUSTSCRIPT.md`](docs/CRUSTSCRIPT.md) for the full syntax and builtin reference, and [`editors/README.md`](editors/README.md) for editor setup.

## Controls

**Browsing**

| Button | Action |
|---|---|
| D-pad | Move pointer (accelerates while held); hovering a link shows its URL |
| A | Open link / activate form control / open inline image viewer under pointer |
| B | Back (or close find results when find is open) |
| SELECT + B | Forward |
| L1 / R1 | Scroll up / down (hold repeats) |
| Double-tap L1 / R1 | Jump to top / bottom of page |
| SELECT + L1 / R1 | Page up / down |
| SELECT + D-pad up/down | Scroll 32 px |
| Y | Open the address bar and on-screen keyboard |
| X | Open the find box (X again with results shown reopens it for editing) |
| SELECT + A | Add/remove bookmark for the current page |
| SELECT + X | Toggle image loading on/off and reload |
| SELECT + Y | Download current page or inline image under pointer |
| SELECT + START | Stop loading the current page or cancel an active download |
| START | Reload current URL (or cycle to the next find match when find is active) |
| MENU | Start page (`navinet://start`) |
| SELECT + MENU | Quit |
| L2 / R2 | Decrease / increase page text size (Compact / Normal / Large) |

Moving the pointer near the top/bottom of the viewport auto-scrolls.

**Image viewer** — D-pad pans (hold accelerates), `SELECT + D-pad` pans 32 px, L1/R1 pan vertically, L2/R2 zoom out/in (10%–800%), A toggles Fit/100%, B closes an inline overlay or goes back from a direct image URL, `SELECT + Y` saves the viewed image, START reloads the direct image, Y opens the address editor, and MENU returns to the start page.

**Find on page** — X opens a bottom-right find box and the on-screen keyboard. B runs the search while editing, START cycles matches when results are shown, B closes find, and X reopens the query. Matches are highlighted amber (all) and orange (current), the view scrolls to the current match, and searching is ASCII case-insensitive across wrapped lines and blocks.

**On-screen keyboard** — US QWERTY layout: row 0 has `1..0` plus a `DEL` backspace key to the right of `0` (11 slightly narrower keys); rows 1–4 keep 10 keys and L2/R2 switch to the symbols layer. D-pad selects a key, A types it (the SHIFT key toggles shift), DEL deletes the character before the caret, Y inserts space, B confirms/goes/searches, START inserts a newline in textarea fields, SELECT provides one-shot shift, L1/R1 move the caret, and X/MENU cancels.

**Form fields (MSCI1/MSCI2/MSCI3/MSCI4)** — A on a text, password or textarea field places an inline block cursor at the pointer; D-pad moves it, START inserts a newline in textareas, R1 pastes the in-app clipboard at the block cursor, A opens the OSK, and B commits the field (X/MENU cancels). While the OSK is open, the text/caret/selection stay in the page field (no duplicate top-bar edit box), the viewport reserves space above the keyboard, and the edited field/caret scrolls into view above the OSK; B commits and START inserts a newline in textareas. Holding A for the inline-edit threshold (`INLINE_EDIT_HOLD_SELECT_SEC`, default 2 seconds) enters selection mode: D-pad extends the selection, L1 copies it to the bounded in-app clipboard, R1 replaces the selection (or inserts at the cursor), X deletes highlighted text (without cancelling the edit), and B returns to the block cursor. Selection-aware typing, space and backspace replace or delete selected text; the clipboard persists across fields and pages for the current app run.

## Settings, themes & fonts

The start page exposes the main settings: Font, Text size, Images and Apply. Theme links apply immediately; named themes recolor the page and browser chrome, while **Default** keeps the original NaviNet look. Bookmark/unbookmark any page with `SELECT + A`.

Settings live in `NaviNet/data/settings.txt`:

```text
images=1
text_size=1
font=0
theme=Default
```

`font` is 0–3 (Terminus, ProggyClean CE, BigBlueTermPlus, DepartureMono); `text_size` is 0–2 (Compact, Normal, Large). Bookmarks are stored in `NaviNet/data/bookmarks.txt`.

## Known limits

- No general JavaScript (only a narrow `<body onload="document.forms[...].submit()">` compatibility shim); JavaScript-heavy sites and app-like pages will not work.
- No modern CSS engine, SVG, WebP, animated GIF (first frame only), EXIF rotation, PDF/video playback, file uploads, `multipart/form-data` or general emoji/CJK text. Bitmap fonts cover BMP Unicode only and do no complex shaping.
- Page, asset and download transfers are cooperative and non-blocking, with bounded page/image/download sizes and cancel; HTML parsing, image decoding, layout, DNS resolution and offline-page reads remain synchronous bounded phases. Downloads have no progress bar or resume, progressive bodies/images are not revealed before load completion, and cookies are in-memory only for the current app run.
- Only local `navinet://pages/...` paths are supported for offline content; there is no `file://` browser, and unknown direct file types show an error page.
- CRustScript is intentionally small: no user-defined structs/enums, user generics, traits, `for` loops, exceptions or JavaScript interop yet. Timers tick at browser frame rate (~30 Hz) with page-scoped limits, and `rand::rng()` is non-cryptographic.

Implementation details, exact caps and diagnostic notes are in [`AGENTS.md`](AGENTS.md) and [`docs/DEVICE.md`](docs/DEVICE.md).

## Desktop (Linux / Motif)

NaviNet also builds as a native Linux desktop app using **libmotif**, with a
Netscape Communicator 4.x inspired layout: Motif menu bar, icon toolbar,
location bar with history, personal toolbar, page viewport with Motif scrollbar,
status bar and native form/find dialogs. It uses the same Sunset Brass NaviNet
logo as the handheld top bar, and changing the browser theme recolors the Motif
chrome (menus, toolbar, fields, scrollbar, icons and logo background) along with
the page. Page content is rendered by the same shared canvas engine as the
handheld build.

| Desktop window | Inline form editing |
|:---:|:---:|
| ![NaviNet desktop Motif window](docs/desktop.png) | ![Desktop inline form editing with selected textarea text](docs/desktop-inline-edit.png) |
| **Theme & Nerd fonts** | **Image viewer** |
| ![Desktop with Dracula theme and Nerd font glyphs](docs/desktop-theme.png) | ![Desktop image viewer showing the NaviNet logo](docs/desktop-viewer.png) |

![Hacker News rendered in NaviNet desktop](docs/desktop-hacker-news.png)

Desktop dependencies (Debian/Ubuntu names): `libmotif-dev`, `libx11-dev`,
`libxt-dev`, `libxext-dev`. Build and run with `make desktop` then
`./build/desktop/navinet`; use `--url URL` or `--geometry WxH` as needed.
`make desktop` copies the CA bundle to `build/desktop/res/cacert.pem` so HTTPS
and HTTPS images work regardless of working directory. Desktop data defaults to
XDG paths (`~/.local/share/navinet`, `~/Downloads/NaviNet`), overridable with
`NAVINET_DATA_DIR`/`NAVINET_DOWNLOAD_DIR`/`NAVINET_PAGES_DIR`. Text fields,
dialogs and selected page text support Ctrl+C/X/V/A clipboard operations
(including external X11 clipboard apps). See [`docs/DESKTOP.md`](docs/DESKTOP.md)
for controls, architecture and limits. Page form text/password/textarea fields
are edited inline with a blinking caret and selection; no edit popup is used.

## Build from source

```sh
make fetch-toolchain   # GCC 8.3 / glibc 2.28 into .toolchain/ (pinned SHA-256)
make                   # cross-compile build/arm/navinet
make desktop           # Linux/Motif desktop build (system libmotif + X11)
make test-host         # 31 native test suites + 180-degree blit check
make package           # copy stripped ARM binary into app/
make dist              # build versioned release zip + notes + SHA-256 sums
make release-notes     # regenerate notes/checksums for the existing zip
```

`make dist` writes `dist/NaviNet-0.2.2.zip`, `dist/NaviNet-v0.2.2.md` and
`dist/NaviNet-v0.2.2-SHA256SUMS.txt`. Verify a release from `dist/` with:

```sh
sha256sum -c NaviNet-v0.2.2-SHA256SUMS.txt
```

Release notes include a changelog since the previous `v*` release tag (override with `scripts/release-notes.sh --since REF`).

Host preview without a device: `make host-smoke`. Optional generated data targets: `make fonts` (Terminus), `make nerd-fonts` (Pillow/FreeType) and `make themes` (`themes.toml`).

Device helpers (`make deploy`, `make run`, `make shot`) load SSH credentials from gitignored `env/miyoo-creds.md` (see `env/miyoo-creds.example.md`) or `MIYOO_HOST`/`MIYOO_PASS`. Full runtime flags, DMFM diagnostics and device notes are in [`AGENTS.md`](AGENTS.md), [`docs/PLAN.md`](docs/PLAN.md) and [`docs/DEVICE.md`](docs/DEVICE.md).

## Under the hood

- **Pure C11** — no C++, no JavaScript engine, no SDL or UI toolkit; single stripped ARMv7 binary (~4.0 MB, release zip ~1.8 MB), only libc/libm linked dynamically.
- **Vendored static dependencies** — mbedTLS 3.6.2 (client-only TLS config), libjpeg-turbo 3.2.2 (C-only streaming JPEG decoder), spng 0.7.4 and zlib 1.4 (streaming PNG/inflate). GIF (first frame), BMP row decoders and the HTML tokenizer/parser are first-party.
- **Direct HTML arena** — the first-party HTML 3.2 pull tokenizer builds blocks, runs, tables, forms, DOM metadata and scripts directly into a document-owned chunk arena; no Gumbo DOM or per-node parser heap trees, with bounded depth, attribute, node and arena caps.
- **Bounded image decode** — JPEG/PNG/GIF/BMP decode via streamed rows without full-resolution RGBA temporaries; inline page images target a 640×480 screen-bounded buffer, direct image-viewer documents cap decoded pixels at 1.5 MP, and natural dimensions are preserved for layout, aspect ratio and viewer coordinates.
- **Stackless cooperative tasks** — Protothreads-style switch continuations drive incremental HTTP/1.1, the staged page loader and downloads without threads or per-resume allocation; synchronous APIs remain thin drivers over the same state machines.
- **Motif desktop frontend** — native Motif widgets provide the Linux chrome/menus/toolbars/dialogs while the shared canvas engine renders page content into an `XmDrawingArea`; the ARM build is unchanged.
- **Handheld rendering** — 640×480 32bpp framebuffer with 180° panel rotation, dirty-rect partial redraws, scroll-shift updates, raw evdev input without grabbing keymon.
- **Memory safety** — first-party code (including the document arena and HTML parser) uses the DMFM checked memory layer (headers/canaries, bounds checks, quarantine and optional guard-page mode); libjpeg-turbo, spng and zlib receive DMFM allocator hooks, while the framebuffer mmap remains on raw memory.
- **CRustScript VM** — lexer, parser/AST, static type checker, bytecode compiler and bounded stack VM with page-scoped arenas; see [`docs/CRUSTSCRIPT.md`](docs/CRUSTSCRIPT.md) and [`AGENTS.md`](AGENTS.md).

## Credits & license

NaviNet is licensed under the **GNU General Public License v3 (GPLv3)**. See [`LICENSE`](LICENSE); packaged builds include `licenses/NaviNet-GPL-3.0.txt`.

Bundled third-party components and fonts are documented in [`THIRD_PARTY.md`](THIRD_PARTY.md) and shipped under `app/licenses/`:

- mbedTLS 3.6.2 (Apache-2.0)
- libjpeg-turbo 3.2.2 (IJG License / BSD-3-Clause)
- spng 0.7.4 (BSD-2-Clause / libpng-2.0) and zlib 1.4 (zlib License)
- Terminus 4.49.1 (SIL OFL 1.1)
- ProggyClean CE Nerd Font (MIT), BigBlueTermPlus Nerd Font (CC BY-SA 4.0), DepartureMono Nerd Font (SIL OFL 1.1)
- Mozilla CA root bundle via curl.se (MPL-2.0)
