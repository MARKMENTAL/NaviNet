# NaviNet

**A Pocket PC / Opera Mini–spirited web browser for the static, retro web — built from scratch in pure C for the Miyoo Mini Plus (OnionOS 4.4).**

NaviNet renders lightweight HTML 3.2 pages directly on the handheld: tables, images, forms, links, bookmarks and a generated start page. No JavaScript, no modern CSS engine, no proxy, no telemetry, no SDL.

| Start page | Themes & Nerd Fonts |
|:---:|:---:|
| ![NaviNet start page](docs/screenshots/start.png) | ![Themes and Nerd Fonts](docs/screenshots/themes-fonts.png) |

![Retro page rendered on device](docs/screenshots/retro-page.png)

## What it is — and who it is for

NaviNet fills the handheld gap for reading the *static* web on a Miyoo Mini Plus: retro sites, simple wikis and documentation, LAN pages, and static HTML forms such as TTRPG character/stat sheets. It fetches HTTP/HTTPS directly on-device and keeps the display model deliberately small and readable — closer to Pocket Internet Explorer / NetFront / Opera Mini than a modern browser.

**Great for:**
- Retro HTML 3.2 sites and personal homepages
- Static HTML TTRPG character/stat sheets with tables and simple GET/POST forms
- Readable text pages, documentation, wikis and LAN-hosted pages
- Bookmarking a small set of go-to pages

**Not for:**
- JavaScript-heavy web apps (Google Sheets, D&D Beyond, Roll20, etc.)
- File uploads, JavaScript-driven logins, in-browser PDF/video playback or multipart forms
- Modern CSS layouts, SVG-heavy pages or general emoji/CJK text

## Install on Miyoo Mini Plus

NaviNet is an OnionOS app folder.

1. Get `NaviNet.zip` (a release build or `make dist`).
2. Extract it so the app files are directly inside `/mnt/SDCARD/App/NaviNet/`:
   `config.json`, `launch.sh`, `icon.png`, `navinet`, `res/`, `licenses/`, `data/`.
   When upgrading, keep your existing `data/` folder.
3. Insert the SD card, boot OnionOS, and open **Apps → NaviNet**.
4. The built-in start page opens. Press **Y** to type an address, or point at a link and press **A**.

NaviNet writes its settings, bookmarks, screenshots and logs under `NaviNet/data/`; downloaded files are saved to `/mnt/SDCARD/NaviNetDownloads/`, and offline device pages live under `/mnt/SDCARD/NaviNetPages/` (created on launch). `SELECT + MENU` quits and returns to OnionOS.

## Features

- **Retro HTML rendering** — headings, paragraphs, lists, preformatted blocks, horizontal rules, centered blocks, colors, links, `<base>`, bold/small/code/underline inline styles and images.
- **Real tables** — `colspan`/`rowspan`, captions, borders, cellpadding/cellspacing, alignment, table/cell backgrounds, width attributes and nested tables.
- **Images** — PNG, GIF (first frame), JPEG and BMP with scaling, borders, left/right floats, `alt` fallback and an images on/off setting.
- **Interactive forms** — text, password, hidden, checkbox, radio, select, textarea, submit, reset, button and image controls; on-screen keyboard editing; GET and POST submission (`application/x-www-form-urlencoded`).
- **Legacy form auto-submit (JDFC1)** — a narrow `<body onload="document.forms[...].submit()">` compatibility shim auto-submits indexed or id/name forms through the normal GET/POST path; it is not a general JavaScript interpreter.
- **Bookmarks & start page** — `SELECT + A` toggles a bookmark for the current http/https page. The generated start page offers FrogFind search, saved bookmarks, quick links, settings and a theme picker.
- **Fonts & UTF-8** — four selectable page families: **Terminus** (broad BMP Unicode), **ProggyClean CE Nerd Font**, **BigBlueTermPlus Nerd Font** and **DepartureMono Nerd Font** (BMP UTF-8 plus Powerline/PUA/Nerd icons, with Terminus fallback).
- **Themes** — 39 terminal-style color themes plus Default, recoloring the page **and** the browser header, footer, scrollbars, form controls and on-screen keyboard.
- **Direct networking** — HTTP/1.1 GET/POST with standard redirect handling, chunked bodies and a bounded in-memory session cookie jar (BCI1), TLS 1.2/1.3 via trimmed mbedTLS, bundled Mozilla CA roots and hostname verification.
- **File downloads (DLI1)** — navigating to non-text/non-HTML responses streams files (PDF, video, archives, etc.) to `/mnt/SDCARD/NaviNetDownloads` with a 64 MiB cap, sanitized unique filenames and `Content-Disposition` support. `text/plain`/text pages still render inline; `Content-Disposition: attachment` forces download. `SELECT + Y` manually downloads the current page or inline image without leaving the page.
- **Image viewer (JPBV1)** — direct JPEG/PNG/GIF/BMP URLs open a full-viewport viewer with Fit/100% toggle, preset zoom (10%–800%), D-pad/shoulder panning, and centered 1.5 MP decoding. Inline images open as an overlay with `A`; `SELECT + Y` saves the viewed image.
- **Offline device pages (ODP1)** — local HTML/XHTML, `.txt`, directories and JPEG/PNG/GIF/BMP images are browsable through `navinet://pages/...` from `/mnt/SDCARD/NaviNetPages` (`NAVINET_PAGES_DIR` override). Directory URLs serve `index.html` or a generated listing; HTML pages resolve relative images and external CRustScript `.crs` files locally. Path traversal/symlink escapes are rejected, offline GET forms work (POST rejected), and offline pages can be bookmarked. The standalone CRustScript timer demo `tests/fixtures/gt_text_race.html` + external script `tests/fixtures/gt_text_race.crs` simulates an abbreviated 5-car, 5-lap Gran Turismo-style text race using `rand::rng()` so every page load plays out differently (copy both files to `/mnt/SDCARD/NaviNetPages/` and open `navinet://pages/gt_text_race.html`).
- **Handheld UI** — gamepad pointer, US-style QWERTY on-screen keyboard (number row on top, shifted US symbols, symbols layer for extras), smooth scrolling with double-tap L1/R1 jump-to-top/bottom quick-scroll, dirty-rect redraws, low idle CPU and a single stripped ARM binary.
- **Find on page** — X opens a bottom-right find box; START runs the search and cycles matches, B closes find. Matches are highlighted in high-contrast amber/orange with black text and the current match scrolls into view.
- **Lightweight memory hardening** — checked allocations, canaries, pointer bounds and quarantined frees (DMFM) are enabled in the shipped ARM build with negligible overhead; an optional guard-page mode (`NAVINET_DMFM_GUARD=1`) tightens use-after-free/overflow detection for debugging.
- **CRustScript scripting** — inline `<SCRIPT TYPE="text/crustscript">` and external `SRC="main.crs"` pages run a compact statically typed, Rust-inspired browser scripting language: functions/recursion, first-class functions and closures with captured cells, function types (`fn(i32) -> i32`), `let`/`mut` and `mut` params, local type inference, `bool`/`i32`/`f64`/`String`/`char`, `if`/`while`, checked integer arithmetic, string concatenation, collections and iterators (`Vec<T>`, arrays `[T; N]`, tuples, `Map<K, V>`, lazy `iter`/`map`/`filter`/`take`/`skip`, terminal `find`/`any`/`all`/`count`/`sum`/`collect`/`for_each`), `Option<T>`/`Result<T, E>` (`Some`/`None`/`Ok`/`Err`) and exhaustive `match` with literal, binding, wildcard, enum and tuple patterns, basic DOM manipulation (`document.write`, `get_element_by_id`, element text, attributes, visibility, create/append/remove), and synchronous DOM events (`click`, `change`, `submit`, `focus`, `blur`, `mouseover`, `mouseout`, `load`) registered with `Element.on(name, callback)`, plus page-scoped timers (`set_timeout(ms, fn() -> ())`, `set_interval(ms, fn() -> ())`, `clear_timer(id)`), and built-in native random numbers (`let mut rng = rand::rng();` with `random_range(1..=100)` / `Range<T>` `..`/`..=` ranges, `random()` in `0.0..1.0`, and `random_bool(p)`). The built-in **CRustScript Playground** (`navinet://playground`, linked from the start page) provides editable samples including live click events, timers, random numbers, Vec iterators, Map lookup and Option/Result matching, console output, compile/runtime diagnostics and execution stats. Vim/Neovim syntax highlighting and `.crs` filetype detection live in `editors/vim/` (VSR1); see `editors/README.md` and `docs/CRUSTSCRIPT.md`.

## Controls

**Browsing**

| Button | Action |
|---|---|
| D-pad | Move pointer (accelerates while held); hovering a link shows its URL |
| A | Open link / activate form control / open inline image viewer under pointer |
| B | Back (or close find results when find is open) |
| SELECT + B | Forward |
| L1 / R1 | Scroll up / down (hold repeats) |
| Double-tap L1 | Jump to top of page |
| Double-tap R1 | Jump to bottom of page |
| SELECT + L1 / R1 | Page up / down |
| SELECT + D-pad up/down | Scroll 32 px |
| Y | Open the address bar and on-screen keyboard |
| X | Open the find box (X again with results shown reopens it for editing) |
| SELECT + A | Add/remove bookmark for the current page |
| SELECT + X | Toggle image loading on/off and reload |
| SELECT + Y | Download current page or inline image under pointer |
| START | Reload current URL (or cycle to the next find match when find is active) |
| MENU | Start page (`navinet://start`) |
| SELECT + MENU | Quit |
| L2 / R2 | Decrease / increase page text size (Compact / Normal / Large) |

Moving the pointer near the top/bottom of the viewport auto-scrolls.

**Image viewer (JPBV1)**

| Button | Action |
|---|---|
| D-pad | Pan image (hold accelerates) |
| SELECT + D-pad | Pan 32 px |
| L1 / R1 | Pan vertically |
| L2 / R2 | Zoom out / zoom in |
| A | Toggle Fit / 100% |
| B | Close inline overlay or Back from direct image URL |
| SELECT + Y | Download viewed image |
| START | Reload direct image URL |
| Y | Open address editor |
| MENU | Start page |

**Find on page** — X opens a small find box in the bottom-right corner and shows the on-screen keyboard. Type a query and press START to search the rendered text; matches are highlighted (amber for all matches, orange for the current match), and the view scrolls to bring the current match into view. START cycles through matches with wrap-around, B exits find, and X reopens the query for editing. Searching is ASCII case-insensitive and can match phrases across wrapped lines/blocks; find clears on navigation, reload, address editing, layout changes or when closing with B.

**On-screen keyboard** — US-style 5×10 layout with the number row on top, QWERTY rows below, shift for uppercase and US shifted symbols (`!@#$…`, `:`/`<`/`>`/`?`), and L2/R2 for the extra symbols layer.

| Button | Action |
|---|---|
| D-pad | Select key |
| A | Type selected key / toggle SHIFT |
| B | Backspace (or close find results when not editing) |
| Y | Space |
| START | Go to typed address, finish editing a form field, or search find text |
| SELECT | One-shot Shift |
| L1 / R1 | Move caret left / right |
| L2 / R2 | Switch letters / symbols layer |
| X or MENU | Cancel address/form field edit or find edit |

## Settings, themes & fonts

The start page exposes the main settings:

- **Settings form** — Font, Text size, Images, Apply.
- **Themes** — click any theme link to apply it immediately. Named themes override site colors and recolor the page plus browser chrome; **Default** keeps site colors and the original NaviNet look.
- **Bookmarks** — add/remove from any page with `SELECT + A`.

Settings are stored in `NaviNet/data/settings.txt`:

```text
images=1
text_size=1
font=0
theme=Default
```

`font` is 0–3 (Terminus, ProggyClean CE, BigBlueTermPlus, DepartureMono); `text_size` is 0–2 (Compact, Normal, Large). Bookmarks are stored in `NaviNet/data/bookmarks.txt`.

## Known limits

- No general JavaScript (only the JDFC1 `<body onload>` `document.forms[...].submit()` auto-submit shim), persistent cookies/local storage, file uploads or multipart/form-data. Basic in-memory session cookies last only for the current app run.
- No local `file://` browser yet; pages should be hosted or served over HTTP/HTTPS (a LAN web server works well for offline sheets).
- No modern CSS engine; table `border` is drawn as a 1 px grid, `nowrap` and row-level align attributes are not implemented, and table widths use an intrinsic estimator.
- Forms submit as `application/x-www-form-urlencoded` via GET or POST. POST bodies reuse the 4 KB form buffer; 301/302/303 redirects switch POST to GET and 307/308 preserve POST, and URL-only history means Back/Forward/Reload re-request pages as GET. `<select>` cycles options rather than opening a popup; multipart/form-data, file inputs, multi-select and image-submit coordinates are not implemented.
- Images have no SVG, WebP or animated GIF support. JPBV1 uses nearest-neighbour scaling, keeps the 1.5 MP decode cap, and does not apply EXIF rotation. Gzip responses are not decoded (NaviNet requests `Accept-Encoding: identity`).
- Bundled fonts cover BMP glyphs only: no supplementary-plane Material Design icons (`U+F0001–F1AF0`), general emoji or CJK; missing codepoints show `?`, and complex text shaping is not implemented.
- Network requests are synchronous: pages have a 2 MB cap, images 1.5 MB each / 20 per page / 8 MB decoded budget, and file downloads stream with a 64 MiB per-file cap. Downloads have no progress bar, cancel or resume. `SELECT + Y` saves HTML/text page source too when used on a page.
- Offline pages are read directly from `/mnt/SDCARD/NaviNetPages` (2 MB page limit, local images use existing 1.5 MB/1.5 MP limits, local external scripts use the 64 KB/8-script limits). Only local `navinet://pages/...` relative assets are resolved offline; unknown direct file types show an error page. Offline pages do not run arbitrary classic JavaScript.
- Modern sites may still render poorly or fail if they require general JavaScript, persistent/third-party cookies, modern CSS or unsupported TLS/HTTP features.
- CRustScript user-defined structs/enums, generics, traits and string/vector formatting are deferred to later passes. Ambiguous collection/enum constructors (`None`, empty `vec![]`, `Map::new()`, `Ok`/`Err`) require a type annotation or expected context; type inference is intentionally lightweight, not Hindley–Milner. `Vec`/`Map` values use reference semantics, and the built-in `str(value)` helper converts primitive values to `String` for console output; collections and enums are inspected via indexing, fields and `match`. `document.get_element_by_id()` returns `Element` directly (runtime error if missing).
- CRustScript timers are serviced from the ~30 Hz browser tick, with a minimum 1 ms interval, a 32-timer per-page cap, at most 16 callbacks per tick, and no wall-clock precision guarantee; timeouts/interval IDs are `i32` handles, callbacks are `fn() -> ()`, and all timers are cancelled when navigating/reloading or closing the page. CRustScript `rand::rng()` uses a native non-cryptographic SplitMix64 PRNG seeded from monotonic time/PID/counter: independent RNG instances get fresh seeds per page load/call, `random_range` accepts `Range<i32>`/`Range<f64>` with `start..end` (exclusive) or `start..=end` (inclusive) and rejects empty ranges, `random()` returns `[0.0, 1.0)`, and `random_bool(p)` rejects probabilities outside `0.0..=1.0`. Event arguments, `preventDefault`, handler removal and timer callback arguments are not implemented yet. CRustScript external scripts are limited to 8 files and 64 KB each; `SRC` bodies ignore inline content, relative URLs resolve against the document/base URL, and fetch errors are reported without stopping remaining inline scripts. Event callbacks are synchronous `fn() -> ()` closures. Only block-level elements and form controls/forms with IDs expose DOM handles.

## Build from source

```sh
make fetch-toolchain   # GCC 8.3 / glibc 2.28 into .toolchain/ (pinned SHA-256)
make                   # cross-compile build/arm/navinet
make test-host         # 27 native test suites + 180-degree blit check
make package           # copy stripped ARM binary into app/
make dist              # build dist/NaviNet.zip
```

Host-only preview (no device or framebuffer needed):

```sh
make host-smoke
NAVINET_FB=build/host/fb.raw NAVINET_AUTOSHOT=1 \
  NAVINET_URL=https://example.com NAVINET_SHOT=build/host/example.ppm \
  build/host/navinet
```

Optional generated data targets: `make fonts` (Terminus), `make nerd-fonts`
(Pillow/FreeType rasterization from `nerd-fonts/`) and `make themes`
(`themes.toml` → `src/ui/themes_data.c`).

Top-level page/form requests default to a 180-second network timeout, override
with `--timeout MS` or `NAVINET_TIMEOUT_MS`; image and external-script fetches
keep their 15-second limit.

For memory-hardening diagnostics, set `NAVINET_DMFM_GUARD=1` to use guarded
mmap allocations/quarantine and `NAVINET_DMFM_STATS=1` to log allocation
statistics at exit. `make DMFM_DISABLED=1 host` builds a raw-libc benchmark
binary; the normal build keeps checked memory management enabled.

Device helpers (`make deploy`, `make run`, `make shot`) load SSH credentials
from gitignored `env/miyoo-creds.md` (see `env/miyoo-creds.example.md`) or
`MIYOO_HOST`/`MIYOO_PASS`; more details are in [`AGENTS.md`](AGENTS.md),
architecture/roadmap in [`docs/PLAN.md`](docs/PLAN.md), and device notes and
soak results in [`docs/DEVICE.md`](docs/DEVICE.md).

## Under the hood

- **Pure C11** — no C++, no JavaScript, no SDL, no UI toolkit.
- Vendored C dependencies statically linked: **Gumbo 0.10.1** (HTML5-tolerant parser), **mbedTLS 3.6.2** (client-only TLS 1.2/1.3 config), **stb_image v2.34** (image decoding).
- Single stripped ARM binary, ~4.0 MB; release zip ~1.6 MB; only libc/libm linked dynamically.
- 640×480 32bpp framebuffer with 180° panel rotation, dirty-rect partial redraws, scroll-shifting backbuffer updates, raw evdev input without grabbing input.
- First-party code uses the DMFM checked memory layer (headers/canaries, interval registry, bounded quarantined frees, tracked scope arenas); vendored libraries and the framebuffer mmap stay on raw libc.
- CRustScript is implemented in pure C11 under `src/script/` as lexer → parser/AST → static type checker → bytecode compiler → bounded stack VM, plus a host bridge to the real document block tree and a playground page. Closures use shared upvalue cells; collections (`Vec`, arrays, tuples, `Map`, iterators) and `Option`/`Result` enums live in scratch/page arenas, and iterator callbacks share the VM step/call budget. A page-scoped persistent runtime keeps callback closures/programs and timer callbacks alive with DMFM compile/scratch/page arenas and deep-promotes callback value graphs (including cycles and captured collections) into the page arena; mutations to persistent collections allocate in the page arena. Timers use a bounded due-time scheduler fed by the browser monotonic clock. `rand::rng()` provides native SplitMix64 RNG values with `Range<T>` values and range/probability sampling.
- Fonts and themes are generated into C data at build/dev time; runtime uses no external font parser or TOML parser.

## Credits & license

NaviNet is licensed under the **GNU General Public License v3 (GPLv3)**. See [`LICENSE`](LICENSE); packaged builds include `licenses/NaviNet-GPL-3.0.txt`.

Bundled third-party components and fonts are documented in
[`THIRD_PARTY.md`](THIRD_PARTY.md) and shipped under `app/licenses/`:

- Gumbo 0.10.1 (Apache-2.0)
- mbedTLS 3.6.2 (Apache-2.0)
- stb_image v2.34 (public domain/MIT)
- Terminus 4.49.1 (SIL OFL 1.1)
- ProggyClean CE Nerd Font (MIT), BigBlueTermPlus Nerd Font (CC BY-SA 4.0), DepartureMono Nerd Font (SIL OFL 1.1)
- Mozilla CA root bundle via curl.se (MPL-2.0)
