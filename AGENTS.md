# AGENTS.MD
This file is a guide to the codebase/workspace for AI Agents and humans as well. It is a light web browser for the Miyoo Mini Plus Linux handheld, tested on OnionOS 4.4.0 beta and the Red Onion 4.6 fork.

# Connecting to the miyoo mini plus via ssh

Device SSH credentials are not stored in git. Put local host/user/password in
the gitignored `env/miyoo-creds.md` (template: `env/miyoo-creds.example.md`).
`make deploy`, `make run`, and `make shot` load that file via
`scripts/device-env.sh`; you can also export `MIYOO_HOST` and `MIYOO_PASS`.

# Directories of concern

Executable Breakdown by Directory

• /mnt/SDCARD/.tmp_update/bin/ — Holds the core system utilities, daemon binaries (like dropbear, keymon, audioserver), and the BusyBox binary/symlinks that make up the OnionOS runtime environment.
• /mnt/SDCARD/App/<AppName>/ — Stores standalone applications visible in the Apps menu (such as Package Manager or Tweaks), each usually containing its own launch.sh wrapper and specific binaries.
• /mnt/SDCARD/Emu/<SystemName>/ — Contains emulator launch scripts (launch.sh) and standalone emulator executables that aren't run through RetroArch.
• /mnt/SDCARD/RetroArch/ — Holds the main retroarch executable alongside .retroarch/cores/ for Libretro shared library cores.

# Project: NaviNet

A from-scratch C browser for HTML 3.2 pages. M3 (HTML parsing, rich layout,
link hit-testing, history) is complete; the original Gumbo-based parser was
replaced by the ADP1 direct-to-arena parser. M4 is complete: 4a (recursive
block/image/form foundation + float-aware layout), 4b (image fetching,
streaming bounded image decoding, floats/alt fallback, SELECT+X image toggle), 4c (real
table layout), 4d (interactive forms + GET submission) and 4e (bookmarks +
generated start page) are done. M5 is complete (NaviNet v0.1.0): 5a
(dirty-rect rendering, partial presents, scroll-shifting backbuffer redraws),
5b (measure-only layout efficiency), 5c (trimmed mbedTLS config + stripped
release binary), 5d (text size presets + fit-to-width polish) and 5e
(packaging polish, GPLv3 licensing and device soak) are done. M6 is complete:
start-page settings, terminal color themes (page + chrome), selectable
Terminus/Nerd font families and broader BMP UTF-8/Nerd glyph support. LDR1
completes cooperative non-blocking page/asset/download loading on stackless
tasks. DESKTOP1 adds a Linux/Motif desktop frontend sharing the browser core;
MSCI1 ports the shared inline field editor's block-cursor/selection/clipboard
workflow to the Miyoo form editor.
See `docs/PLAN.md` for the full architecture, feature scope and roadmap.

## Layout

```
src/main.c             app modes, navigation glue, loading/error flow
src/platform/          fbdev, evdev, logging, DMFM checked memory runtime, stackless task macros
src/canvas/            clipping canvas, PPM screenshots, VGA canvas_text helper
src/text/              UTF-8, font metrics/draw, Terminus/Nerd generated data, font-family/text-size enums
src/doc/               recursive block model + document chunk/bump arena (arena.*)
src/layout/            recursive layout, float context, line breaking, OP_TEXT/RECT/HLINE/IMAGE/CONTROL
src/image/             image model, bounded streaming JPEG/PNG/GIF/BMP codecs, DMFM libjpeg memory manager
src/form/              form/form_control model, options, defaults/reset, query encoding
third_party/libjpeg-turbo/ vendored 3.2.2 C-only decoder src + wrapper/ (decoder only)
third_party/spng/      vendored spng 0.7.4 PNG decoder
third_party/zlib/      vendored zlib 1.4 inflate/deflate runtime
src/net/               url, charset, incremental HTTP/1.1 jobs (GET/POST, bounded cookie jar), cooperative downloads, offline pages, mbedTLS TLS/config, async/sync loader
src/html/              first-party pull HTML tokenizer/direct builder, entities, color parsing, JDFC1 onload shim
src/ui/                browser chrome/state, shared navigation session, image viewer, OSK, start page, playground, themes, bookmarks, settings, storage, pointer, test pattern
src/desktop/           Linux/Motif frontend: controller, Motif widgets/Xt loop, X11 surface, icons, desktop main
src/script/            CRustScript: value model, lexer, AST/parser, type checker, bytecode compiler, VM/builtins, DOM host, runtime arenas
third_party/mbedtls/   vendored mbedTLS 3.6.2 (library/, include/, LICENSE)
nerd-fonts/           source TTF/OTF for selectable Nerd Font families
themes.toml           source terminal color themes (39)
app/                   OnionOS app (config.json, launch.sh, icon.png, res/cacert.pem, licenses/)
scripts/               toolchain, font/theme generators, mbedTLS, release notes, deploy, run, screenshot, icon
editors/               CRustScript Vim/Neovim syntax definitions (VSR1)
docs/                  CRustScript syntax reference, device notes and plan
```

## Build / deploy

```sh
make fetch-toolchain   # GCC 8.3 / glibc 2.28 into .toolchain/ (pinned SHA-256)
make                   # cross build: build/arm/navinet
make test-host         # native tests: 31 suites (fonts, layout, browser/OSK, URL, charset, HTML, html_arena, async_load, desktop, foundation, image, image_view, offline_pages, stream_image, table, form, bookmarks, render, textsize, theme, font, find, dmfm, crs, crs2, crs3, crs4, crs5, http, input, 180° blit)
make host-smoke        # host build + PPM/PNG screenshot, no device needed
make desktop           # Linux/Motif desktop build (needs system libmotif/X11 dev)
make desktop-smoke     # print desktop binary version
make fonts             # regenerate src/text/fonts_data.c from Terminus 4.49.1 (all BMP glyphs)
make nerd-fonts        # regenerate src/text/nerd_fonts_data.c from nerd-fonts/ (Pillow)
make themes            # regenerate src/ui/themes_data.c from themes.toml
make fetch-mbedtls     # re-vendor third_party/mbedtls from pinned mbedTLS 3.6.2
make fetch-jpeg        # re-vendor third_party/libjpeg-turbo 3.2.2 (pinned tarball)
make fetch-spng        # re-vendor third_party/spng 0.7.4 (pinned tarball)
make fetch-zlib        # re-vendor third_party/zlib 1.4 (pinned tarball)
make package           # copy stripped ARM binary into app/
make deploy            # scp app/ (binary, res/, licenses/) -> /mnt/SDCARD/App/NaviNet
make run               # run over SSH with MainUI stopped; SELECT+MENU quits
make shot              # autoshot on device + pull build/shot/shot.png
NAVINET_URL=https://example.com make shot   # live page autoshot
make dist              # versioned zip + release notes + SHA256SUMS
```

Useful runtime flags/env: `--url URL` (`NAVINET_URL`), `--test-pattern`
(`NAVINET_TEST_PATTERN=1`) for the M0 diagnostic screen, `--scroll N`
(`NAVINET_SCROLL=N`), `--insecure` (`NAVINET_INSECURE=1`, debug only),
`NAVINET_SHOT`, `NAVINET_AUTOSHOT=1`, `NAVINET_CA_BUNDLE`,
`NAVINET_TIMEOUT_MS`/`--timeout MS` (top-level page/form timeout, default
180000 ms; image/script fetches stay at 15 s), `NAVINET_DOWNLOAD_DIR`
(default `/mnt/SDCARD/NaviNetDownloads`), `NAVINET_PAGES_DIR` (default
`/mnt/SDCARD/NaviNetPages`), `NAVINET_SHOW_OSK`, `NAVINET_FB`, `NAVINET_INPUT`,
`NAVINET_DMFM_GUARD=1` (guarded mmap/quarantine mode), `NAVINET_DMFM_STATS=1`
(log DMFM stats at exit), `NAVINET_DMFM_QBLOCKS`/`NAVINET_DMFM_QBYTES`
(quarantine limits); build with `DMFM_DISABLED=1` for raw-libc benchmarking.

The binary must stay compatible with glibc 2.28. Only libc/libm may be linked
dynamically; vendor everything else statically.

## Device facts (verified)

- `/dev/fb0` is 640x480, 32bpp XRGB, stride 2560. The panel is mounted upside
  down: keep a logical backbuffer and rotate dirty rows when blitting.
- Input is raw evdev on `/dev/input/event0`; do not use `EVIOCGRAB` (keymon
  needs the device). A=space, B=leftctrl, X=leftshift, Y=leftalt,
  SELECT=rightctrl, START=enter, MENU=esc. Full map in `src/platform/input.h`.
- `vi.yoffset` may be 0 or 480 depending on MainUI's active virtual page; add
  it to every blit row (the sysfs `pan` file can be stale).
- Search `res/cacert.pem`: the device app folder ships the CA bundle there;
  host runs fall back to `app/res/cacert.pem`. Lazy-init TLS on first fetch.
- Apps are `/mnt/SDCARD/App/<Name>/` with `config.json` (relative `icon` and
  `iconsel` work; 74x74 PNG) and `launch.sh`. OnionOS and Red Onion suspend
  MainUI while the app runs. When testing over SSH, do `killall -STOP MainUI` /
  `-CONT` around it. Red Onion v4.6.0 SSH logins start in `/` instead of
  `/mnt/SDCARD`; use absolute paths or `cd /mnt/SDCARD` for manual commands
  (the deploy/run/shot scripts already use absolute paths).
- No CA certificate bundle is installed by OnionOS; NaviNet bundles its own.
- Screenshot helper: `make shot` runs `NAVINET_AUTOSHOT=1` and pulls the PPM;
  set `NAVINET_URL` in the environment to autoshot a live page.

## Conventions

- C11, warnings clean (`-Wall -Wextra ...`), no SDL, no JavaScript.
- Keep the framebuffer and browser engine separate; the host build must render
  to a plain file for tests.
- All app writes go under `app/data/` on the device (logs, screenshots,
  settings, bookmarks). Use `ui/storage.*` for `NAVINET_DATA_DIR`/`data` paths.
- Prefer bitmap fonts and 1-bit glyph blits; this device has no GPU.
- Fonts are `const struct font` objects; use `layout_fonts_for_family()` for
  page faces and `&font_small`/`&font_body` for chrome controls as appropriate.
- Layout ops (`OP_TEXT`, `OP_RECT`, `OP_HLINE`) use page coordinates; the
  browser translates by `viewport_y - scroll_y` and clips to the viewport.
- Browser controls (M3): D-pad moves the pointer, hovering a link outlines it
  and shows the target in the status bar; A opens the link, B goes back,
  SELECT+B goes forward, L1/R1 scroll while held (double-tap L1 = top,
  double-tap R1 = bottom via QSI1 tap state; SELECT+L1/R1 page),
  SELECT+D-pad 32 px, Y opens the OSK/address bar, X opens find (FI1),
  SELECT+X toggles images and reloads, SELECT+Y downloads the current page/inline
  image under the pointer (in viewer, downloads viewed image), START reloads
  (or cycles find matches),
  MENU loads `navinet://start`, SELECT+MENU quits.
  While editing: D-pad selects keys on the QWERTY/symbol layers, A types,
  DEL (row 0, right of 0) backspace, Y space, B go (address bar), done (form
  field) or search (find), START newline in textarea fields, SELECT shift,
  L1/R1 caret, L2/R2 layer, X/MENU cancel.
  While find results are shown: START cycles matches, B closes find, X
  reopens the query editor; find clears on load/relayout/address edit.
  Form controls are activated with A under the pointer: text/password/textarea
  open the OSK, checkbox
  toggles, radio selects exclusively by name within the form, select cycles
  options, reset restores defaults, submit/image submits with GET.
- Navigation uses a pending-URL handoff from browser to main:
  `browser_take_pending` → load → `browser_commit_document` (updates history
  based on `nav_mode`) for final pages; loading pages use
  `browser_load_document` without history changes. Main owns the network fetch
  and calls `browser_load_document` for the loading page.
- HTML parsing (`src/html/html_tokenizer.c`, `src/html/html_entities.c`,
  `src/html/html_parse.c`, `src/doc/arena.*`) is first-party ADP1: a pull
  tokenizer decodes tags/attributes/entities and drives a direct builder with
  a style state (bold/small/code/underline/color/font size/href) into blocks/
  runs/tables/forms/DOM metadata/scripts. Document-owned strings and model
  arrays are allocated from a DMFM-backed chunk/bump arena, not individual
  checked blocks; details are in the ADP1 section below.
- Document colors use `DOC_COLOR_SET | 0xRRGGBB` so explicit black differs from
  the default. Link ops carry `href`; browser hit-tests `OP_TEXT` and `OP_IMAGE`
  ops with href.
- 4a foundation: `struct block_list`/`block.children` support nested content;
  `text_run` can carry an image or form control; `layout_ctx` holds document
  floats (left/right image floats narrow line regions); draw ops add
  `OP_IMAGE` (top-left y) and `OP_CONTROL`; `canvas_blit_image` does scaled
  nearest-neighbour alpha blending. `doc->body` replaces the old top-level
  `doc->blocks` fields.
- 4b images: the HTML parser creates `struct image` entries (deduped by URL +
  alt + attrs) with resolved URL, alt/fallback, width/height, align left/right,
  hspace/vspace, border. Loader fetches images after HTML sequentially:
  1.5 MB per-image download cap, 4096 px natural dimension cap, 8 MB decoded
  page budget and 16 MB raw image download page budget (inline targets plan to
  <=640×480; direct viewer docs decode to <=1.5 MP while preserving natural
  dimensions); no fetch-count cap beyond the parser's 256 image-entry limit;
  failures mark `failed` and
  layout renders the fallback text instead of `OP_IMAGE`. Decoded pixels are
  0xAARRGGBB via the SDI1 streaming codecs (`src/image/image_*.c`; see below).
  `src/ui/settings.*` stores `images=0/1` and `text_size=0/1/2` in
  `<NAVINET_DATA_DIR or data>/settings.txt`; browser_init reads them, SELECT+X
  toggles images and requests a reload, L2/R2 changes page text size.
- 4c tables: parser builds `BLOCK_TABLE` blocks with `struct table` (rows,
  cells, caption block list, border/cellpadding/cellspacing/width/align/bgcolor);
  cells hold a `block_list` (nested content, nested tables). Cell defaults:
  colspan/rowspan=1, th centered bold, td left, valign top; colspan clamped
  1..64, rowspan 1..200. The parser treats tbody/thead/tfoot as transparent
  containers and recovers implicit rows/cells.
  Layout (`layout_table` in `src/layout/layout.c`): occupancy grid with spans
  (max 64 columns), intrinsic min/max measurement for column allocation
  (`measure_block_list_minmax`/`measure_table_minmax`), fit-to-width px/%
  widths, row heights with rowspan minimums, cellpadding/cellspacing, cell and
  table backgrounds, 1 px border grid when `border > 0`, caption laid out above,
  cell content laid out recursively with isolated float contexts and optional
  center/right alignment override. Budgets/limits: table depth 8, cell counts
  bounded by parser row/cell caps (4096 rows / 32768 cells).
- 4d forms: `html_parse.c` builds `struct form` (action/method) and
  `form_control` entries (kind, name, value/default, label, checked/default,
  disabled, size/rows/cols, options with selected/default); `input` types
  text/password/hidden/checkbox/radio/submit/reset/button/image, `select`/
  `optgroup`/`option`, `textarea`, `button`; controls become hidden or
  `OP_CONTROL` runs. `src/form/form.c` provides labels/selected values,
  `form_reset`, and `form_build_query` (x-www-form-urlencoded: safe bytes,
  `+` spaces, `%HH`). Browser: hovering a control highlights it and shows a
  status hint; A activates it. Text/password/textarea edit through the shared
  inline editor and OSK buffer (`edit_control`), commit on B and cancel on
  X/MENU; password fields are masked in the page field, and the top bar no
  longer duplicates form-field text while the OSK is open. Checkbox toggles,
  radio unchecks same-name
  radios in the form, select cycles, reset calls `form_reset` + relayout,
  submit/image builds a form-urlencoded query and resolves action (missing
  action = current page URL) via `url_resolve`. GET replaces any existing
  query, while POST (PRF1) preserves the action query and sends the body
  separately (see PRF1 below); disabled controls ignore activation. Layout
  sizes controls (text size chars, textarea rows/cols,
  select widest option, buttons label); browser draw function renders fields,
  buttons, checks/radios, disabled dimming and editing borders.
- 4e bookmarks/start page: `src/ui/bookmarks.*` persists
  `<NAVINET_DATA_DIR or data>/bookmarks.txt` as `url<TAB>title` lines with
  sanitized titles, URL dedupe, 64-entry cap and atomic tmp+rename writes.
  Browser `SELECT+A` (while browsing, when `select_held`) toggles the current
  http/https document URL/title before link/control activation and reports
  status (`Bookmark added`/`Bookmark removed`/`Cannot bookmark this page`/
  `Bookmark list full`/save error). `src/ui/start_page.*` generates
  `navinet://start` with a FrogFind search form (`action=http://frogfind.com/`,
  GET, `name=q`), bookmark links or an empty hint, quick links and footer; it
  replaces the old static demo page. `src/ui/storage.*` centralizes data-dir
  paths for settings/bookmarks. Tests: `tests/test_bookmarks.c`.
- 5a rendering: `browser` maintains a small damage-rect list (`ndamage`,
  merged/clipped, full-screen on overflow/invalidation). Visual mutations call
  damage helpers (top bar, viewport rects, hover/control op bounds, status bar,
  OSK panel/key rects, pointer old/new via `drawn_pointer_*`). `canvas` has
  save/restore/intersect clip helpers so nested draw clips respect damage
  rects. `browser_render_damage` clips each rect, draws layers in order and
  returns rects for partial `fb_present_rect`; `browser_render` wraps it.
  Scrolling records a pending shift (`rendered_scroll_y`, `rendered_valid`,
  `scroll_shift_pending`): `browser_render_damage` memmoves content rows in the
  backbuffer, damages exposed bands, scrollbar, pointer ghost and hover/status
  updates, and presents full screen for shifted frames; other interactions use
  partial presents. `browser_invalidate_all` forces full redraw (tests).
  Makefile uses `-MMD -MP` header dependencies. Tests: `tests/test_render.c`
  checks pixel equivalence with full redraw plus partial `fb_present_rect`.
- 5b layout efficiency: `layout_op()` returns NULL when `ctx->out == NULL`,
  making all emit helpers safe no-ops; `measure_block_list_height` runs a
  measure-only `layout_block_list` pass without allocating a temporary
  `struct layout`/op array. `layout_table` skips the final cell-content layout
  pass when `out == NULL` since heights are already computed from row/span
  measurements. `tests/test_table.c` includes a 160-row nested/spanned stress
  table; a 300-row / 48 KB fixture rendered on device with VmHWM ~6000 KB.
  Existing caps remain (2 MB page body, image budgets, table depth 8, 64
  columns); no extra layout cap was needed after profiling.
- 5c TLS/binary: `src/net/mbedtls_navinet_config.h` is passed as
  `MBEDTLS_USER_CONFIG_FILE` to app and mbedTLS builds; it trims mbedTLS to a
  TLS 1.2/1.3 client (no DTLS/server/tickets/ALPN/renegotiation/PKCS/x509
  write/legacy ciphers/PKCS#5/7/12/PSA storage/net/timing/debug/self-test;
  keeps ECDHE-RSA/ECDSA, AES-GCM/AES-CBC, ChaCha20-Poly1305, NIST P-256/384/521
  and X25519, RSA/ECDSA, PEM/X.509 cert parse, SHA1/256/384/512, entropy/
  CTR_DRBG/PSA crypto). `http.c` loads the CA bundle with stdio and
  `mbedtls_x509_crt_parse` (allowing `MBEDTLS_FS_IO` off). Makefile sets
  `STRIP ?= $(CROSS)strip`; `make package` copies then strips `app/navinet`
  while `build/arm/navinet` remains unstripped. Verified TLS 1.3 on
  example.com/Hacker News, TLS 1.2 via local OpenSSL s_server (`--insecure`)
  on host + device, FrogFind HTTP, and CA bundle parsing. ARM text ~736 KB
  (was ~983 KB), stripped package ~723 KB.
- 5e release/packaging: Makefile `VERSION := 0.1.0` (passed via
  `-DNAVINET_VERSION`; start page footer uses it). NaviNet is licensed GPLv3:
  root `LICENSE` and `app/licenses/NaviNet-GPL-3.0.txt`; README/THIRD_PARTY
  updated for GPLv3 compatibility. `make dist` copies
  `config.json launch.sh icon.png navinet licenses res LICENSE README.md
  THIRD_PARTY.md` plus an empty `data/`, forces 755 on launch.sh/navinet, and
  produces `dist/NaviNet.zip` (~486 KB). Source/test/mbedTLS build rules now
  depend on `Makefile` (and mbedTLS config header) to avoid stale version/flag
  builds. Soak: 12-URL matrix x2 rounds (24 loads) all exit 0; local fixtures +
  remote sites verified; idle example.com 0 CPU ticks/5s, ~3.3 MB VmHWM;
  Hacker News ~4.2 MB VmHWM, 2 ticks/5s, stable RSS.
- M6 settings/fonts/themes: `struct navinet_settings` holds images, text_size,
  font_family and theme_index; `settings_load`/`settings_save` atomically write
  `images=`, `text_size=`, `font=0..3`, `theme=<name>` to `settings.txt` with
  existing wrappers preserved. Start page (`ui/start_page.c`) generates Search,
  Settings (font/text size/images selects + Apply, action
  `navinet://settings`), Bookmarks, Quick links and a 2-column Themes table of
  `navinet://settings?theme=N` links. Browser intercepts internal
  `navinet://settings` form submits and link clicks, applies/validates fields,
  updates in-memory state, relayouts and requests `navinet://start` reload.
  `src/text/text_size.h`/`font_family.h` define enums; `layout_fonts_for_family`
  prebuilds Compact/Normal/Large role maps for Terminus + ProggyClean CE +
  BigBlueTermPlus + DepartureMono. Terminus `scripts/gen-fonts.py` now embeds
  all ~1355 BMP glyphs per face with sparse ranges; Nerd bitmap faces in
  `src/text/nerd_fonts_data.c` are generated from `nerd-fonts/` TTF/OTF by
  `scripts/gen-nerd-fonts.py` (Pillow/FreeType; BMP U+0020..FFFF only, no
  supplementary Material Design U+F0001..F1AF0), three roles matching 16/24/32
  line heights, shared regular/synthetic-bold structs, Nerd→Terminus fallback.
  M6.1 fixed row packing in gen-nerd-fonts.py (each output byte now packs only
  its own 8-pixel slice instead of wrapping `x & 7` into byte 0 for widths >8),
  added an unpack-vs-Pillow-mask self-check for every generated glyph, and
  added `test_nerd_row_packing` regression checks for `e` in Proggy/BigBlue/
  Departure body/heading faces.
  `struct font` has 32-bit glyph bit offsets, sorted `font_range` tables,
  fallback pointer and `synthetic_bold`; `font_glyph_from` resolves source for
  width/draw. `themes.toml` (39 themes) is compiled by `scripts/gen-themes.py`
  into `src/ui/themes_data.c`; `ui/theme.c` exposes Default + named lookup.
  `struct ui_theme` covers page/chrome/controls/OSK/scrollbars; named themes
  override site colors and chrome, Default keeps original behavior. Browser and
  layout use runtime theme pointers through `layout_options`; tests:
  `tests/test_theme.c`, `tests/test_font.c`, `tests/fixtures/utf8_nerd.html`.
  Source Nerd font licenses/notice are in `app/licenses/`; current stripped
  package ~3.9 MB (~6.8 MB unstripped), release zip ~1.6 MB (M6 approved 3–4 MB
  binary budget).
- KF1 OSK layout: 5×10 US-style keyboard (`struct osk_key` now has optional
  `shift_label`/`shift_text` for non-letter shifted symbols): row0 `1..0`,
  row1 `qwertyuiop`, row2 `asdfghjkl;`, row3 `zxcvbnm,./`, row4
  SHIFT/.com/.org/.net/www./https:/http:///?/= (kept shortcut row). SELECT
  shifts letters uppercase and US symbols (`1`→`!`, `;`→`:`, `,`→`<`, `.`→`>`,
  `/`→`?`, `=`→`+`); L2/R2 symbols layer retained for extra characters.
  Tests updated in test_browser/test_form/test_render; device OSK screenshot
  verified.
- QSI1 quick-scroll: `browser` tracks `l1/r1_tap_press`, `l1/r1_last_tap`,
  `l1/r1_tap_suppress` (cleared by `clear_held` on load/editor). A quick tap is
  press→release ≤0.30 s; a second non-SELECT press within 0.35 s of the tap
  release jumps to top (L1) or `max_scroll` (R1) via `browser_set_scroll` and
  sets status `Top`/`Bottom`, suppressing hold-scroll until release. Long
  holds, slow taps, SELECT+L1/R1 paging and OSK L1/R1 caret movement do not
  trigger quick-scroll. Tested in `tests/test_browser.c`.
- FI1 find: `struct browser` keeps `find_active`/`find_editing`, a
  `find_query[128]` buffer, `find_current`, `find_truncated`, and allocated
  `find_matches` (`struct find_match` = per-op `find_span` byte ranges plus page
  rects). X opens the bottom-right find box using the shared OSK edit buffer;
  B executes a search while editing (empty query stays editing with
  `Enter find text`), START cycles matches when results are shown, B closes
  results, X reopens the query, and Y/address
  edits, loads and relayouts clear find state. Search flattens `OP_TEXT` ops in
  layout order, lowercases ASCII, inserts synthetic spaces between non-contiguous
  visual groups/lines, scans non-overlapping matches (stored cap 1024 flagged by
  `find_truncated`), and maps hits back to op byte offsets/rects.
  Rendering draws amber (`#ffd54a`) backgrounds for all matches and orange
  (`#ff8c00`) for the current match, with black matched text; the find box
  floats bottom-right (above the OSK while editing) using theme field/accent
  colors. Scrolling stays full viewport damage while find is active (pixel shift
  disabled); damage tracks box/OSK/status/highlight rects/viewport. Tests:
  `tests/test_find.c` (18th suite) and find incremental-equivalence coverage in
  `tests/test_render.c`.
- DMFI1 memory layer: `src/platform/dmfm.{c,h}` mediates all first-party
  allocations (`dmfm_malloc/calloc/realloc/free/strdup`), bulk `memcpy`/
  `memmove`/`memset`, and `DMFM_FREE` nulling; vendored libraries and the
  framebuffer `mmap` remain raw. Each block has an in-band header (`magic`,
  size, state, provenance) + leading/trailing canaries (`0xC5`), plus a sorted
  interval registry supporting exact and interior pointer checks. Bulk ops
  strictly validate managed blocks (bounds/state/overlap) while unmanaged
  stack/static/mmap pointers pass through; foreign/interior/double free,
  UAF, canary damage, overflow and memcpy overlap abort with provenance.
  Freed payloads are poisoned (`0xDD`) and held in a bounded FIFO quarantine
  (default 32 blocks / 128 KB; oversized blocks bypass), then evicted. Guard
  mode (`NAVINET_DMFM_GUARD=1` or `dmfm_set_guard_mode(true)`) uses mmap with
  a trailing `PROT_NONE` page and mprotects quarantined payloads for immediate
  SIGSEGV on stale accesses. `struct dmfm_arena` is a tracked scope arena
  whose items are normal checked blocks (stats + reset/free); `layout_table()`
  scratch arrays use it. `dmfm_get_stats()` and `NAVINET_DMFM_STATS=1` expose
  live/peak/quarantine/guard counters. Tests: `tests/test_dmfm.c` (19th suite)
  plus existing suite coverage under wrappers; `make DMFM_DISABLED=1 host` is
  the raw-libc fallback. Device checked and guard builds render byte-identical
  autoshots with negligible timing difference.
- CRS1 CRustScript v0.1: `src/script/` implements the first vertical slice.
  `crs_value` owns tagged runtime values (`unit/bool/i32/f64/String/char/
  Element`), formatting/equality and checked i32 helpers. `crs_lexer` produces
  source-span tokens; `crs_parser` builds arena AST (functions, let/mut,
  if/else/while/return, expressions/methods, `str()` intrinsic); `crs_check`
  does scopes, local inference, immutable-let/mutable-mut checks, function/
  return/host-method signature validation and compile diagnostics with line/col;
  `crs_compile` emits compact stack bytecode/constants (no closure metadata);
  `crs_vm` executes with bounded stack (256), call depth (64), default 200k
  steps, 512 KB scratch cap, short-circuit logic, checked i32 arithmetic/div/
  overflow and runtime error positions; `crs_host` implements
  document.write/get_element_by_id/create_element and Element
  set/get_text, set/get/remove_attribute, set_visible, append/remove_child;
  `crs_runtime` orchestrates compile/run with DMFM compile/scratch/page arenas
  and stats. Types: bool/i32/f64/String/char/()/Element plus internal Document.
  `html_parse` preserves lightweight `dom_element` metadata (tag, DOM id,
  attrs, parent, stable element id, detached block) linked to `block.element_id`
  and collects inline `<SCRIPT TYPE="text/crustscript">` sources in document
  order (other script types ignored); `browser` executes those scripts before
  final layout. DOM mutations update the real block tree; `block.hidden` is
  skipped by layout; `set_attribute` stores/retrieves attrs (layout effects
  beyond visibility are deferred). `ui/playground.c` generates
  `navinet://playground` with sample links and an editable textarea form;
  browser intercepts `navinet://playground` form submits into a URL query, and
  main dispatches internal playground/start pages. Host output capture feeds
  the PRE console with errors/status/step/scratch stats. `tests/test_crs.c`
  (20th suite) covers parser/checker diagnostics, VM functions/recursion/
  control flow/overflow/limits, DOM host operations, inline HTML scripts,
  playground samples/errors/run-form path and DMFM cleanup; also passes under
  `NAVINET_DMFM_GUARD=1`. Device verified playground console, DOM update
  sample and a local inline-script page. Collections and Option/Result/match
  landed in CRS3; structs/enums, generics, traits and timers remain deferred
  (CRS4+).
- CRS2 interactivity pass: CRustScript now supports function types
  (`fn(T...) -> R`), closures with optional typed params, inferred closure
  return types/default i32 for unconstrained params, first-class function
  values/calls, recursive mutable closure bindings, and shared upvalue cells
  (all frame locals are boxed cells; compiler resolves lexical locals/upvalues,
  emits `OP_CLOSURE`/`OP_LOAD_UPVALUE`/`OP_STORE_UPVALUE`/`OP_CALL_VALUE`).
  `crs_heap` promotes closure/cell graphs into the persistent page arena at
  event registration and when assigning into persistent cells; scratch resets
  per script/callback. `crs_runtime` keeps multiple programs per page, exposes
  `compile_program`/`run_program`/event dispatch/load dispatch and persists in
  `browser->script_runtime` for page lifetime (freed on navigation/reload and
  `browser_free`). `html_parse` collects `<SCRIPT TYPE="text/crustscript">
  SRC="...">` entries in order and resolves relative URLs against base/doc; the
  loader fetches up to 8 external `.crs` files (64 KB each, HTTP/HTTPS, text or
  octet-stream MIME) and records per-script load errors; inline bodies are
  ignored when `SRC` is set. Form/control DOM elements with IDs now link to
  `form_control.element_id`/`form.element_id`; `draw_op.element_id` carries
  element/control ownership from layout for hit-testing. `Element.on(event,
  fn() -> ())` supports click/change/submit/focus/blur/mouseover/mouseout/load;
  browser dispatches click before default activation, change on checkbox/radio/
  select/text-field commit, focus/blur around control editing, submit before
  form submission, mouseover/mouseout on pointer element changes, and load
  after initial layout; callback DOM mutations relayout/damage. Playground is
  now generated as a document containing a CRustScript source unit executed by
  the browser persistent runtime (console/status fields updated from captured
  writes/errors/stats) and includes a live click-event sample. Tests:
  `tests/test_crs2.c` (21st suite) covers closures/captures/function types/
  recursive closure, event lifecycle and persistent captures, event errors,
  external parsing/order/errors, and playground event sample; passes under
  `NAVINET_DMFM_GUARD=1`. Device verified external `.crs` fetch/execution and
  playground event click updating target/console/status.
- CRS3 collections/iterators/match pass: types now include parameterized
  `Vec<T>`, `[T; N]` arrays, tuples, `Map<K, V>`, `Option<T>`, `Result<T, E>`
  and `Iterator<T>` (`crs_types`), plus `mut` parameters and generalized
  assignment targets (variables/indexes). Syntax adds `vec![...]`, array and
  tuple literals, `Type::method()` static calls (`Vec::new`, `Map::new`),
  `v[i]` indexing/assignment, tuple `.0` access, `Some`/`None`/`Ok`/`Err`
  constructors and `match`/patterns (wildcards/bindings, bool/int/float/string/
  char literals, `Some`/`None`, `Ok`/`Err`, tuples). Checker does lightweight
  contextual inference (annotations/expected types for ambiguous constructors,
  empty `vec![]`, `Map::new`, `Ok`/`Err`), validates builtin method/static call
  signatures and callback types (`.map` infers closure return), enforces
  mutable bindings for mutating methods/index assignment, and checks match
  exhaustiveness over bool/Option/Result/tuple matrices. Runtime values add
  heap objects `crs_seq` (Vec/array), `crs_tuple`, `crs_map`, `crs_enum`, and
  `crs_iterator`; `crs_builtins.h` IDs cover Vec/array `len/is_empty/push/pop/
  get/set/insert/remove/iter`, Map `insert/get/contains_key/remove/iter/len/
  is_empty`, iterator adapters `map/filter/take/skip` and terminals `find/any/
  all/count/sum/collect/for_each`. VM adds opcodes for collection/tuple/enum
  creation, enum tag/payload, index get/set, tuple field get, builtin calls and
  match-failure; builtin callbacks invoke closures reentrantly sharing the
  same frame stack, step budget and scratch arena. `crs_heap` deep-promotes
  collection/enum/iterator/tuple/closure/cell graphs with alias/cycle maps;
  persistent collection mutation reserves/copies into the page arena and
  promotes inserted values. `crs_host`/`crs_runtime` keep a per-run promotion
  state cleared before scratch resets so multiple `Element.on` callbacks
  capturing the same vec/map/scalar share persistent cells/collections.
  Playground samples add Vec filter/map/collect iterators, Map lookup and
  Option/Result/match, and `tests/test_crs3.c` (22nd suite) covers language/VM
  feature chains, compile/runtime diagnostics, persistent event collections and
  shared captures, playground samples and DMFM cleanup; passes under
  `NAVINET_DMFM_GUARD=1` and on device (cross-compiled suite + local HTTP CRS3
  fixture autoshot).
- PRF1 POST forms: `http_request`/`http_post`/`http_get` in `src/net/http.c`
  share one HTTP/1.1 implementation; POST writes `Content-Type` (default
  `application/x-www-form-urlencoded`, CR/LF rejected) and exact
  `Content-Length` plus the body after the headers. Redirects follow standard
  browser rules: 303 and 301/302-from-POST switch to GET and drop the body,
  while 307/308 preserve POST/body/content-type (existing 6-hop limit applies).
  `src/net/loader.c` factors response-to-document handling and adds
  `load_request_document` (GET wrapper `load_url_document` unchanged).
  `browser` stores pending method plus a `BROWSER_FORM_BODY_MAX` (4096) body
  buffer, exposes `struct browser_request` via `browser_take_request`, keeps
  `browser_take_pending` as a GET-only compatibility wrapper, and `main.c`
  dispatches pending GET/POST requests through a shared load path. History
  stays URL-only, so Back/Forward/Reload remain GET requests. Tests:
  `tests/test_http.c` (23rd suite) spins local loopback servers to verify POST
  wire format/body/Content-Length, empty bodies, GET regression, 301/302/303→GET
  and 307/308 POST-preserving redirects, loader POST HTML decoding, header/body
  validation and max-body limits; `tests/test_form.c` verifies POST action query
  preservation, encoded body/submit values, empty-action URLs, oversized POST
  rejection and pending-request handoff. Passes host normal and
  `NAVINET_DMFM_GUARD=1`; cross-compiled tests and a local HTTP POST echo fixture
  with a UI submit harness verified POST on-device (see `docs/DEVICE.md`).
- JDFC1 legacy form auto-submit: `document` now records the raw `<body
  onload="...">` attribute (`body_onload`, owned via `doc_strdup_len`) and
  `struct form` stores its `name` attribute (`form_set_name`) alongside the
  existing id/dom element mapping. `src/html/js_compat.{c,h}` implements a
  deliberately narrow evaluator (not general JS): it accepts whitespace,
  newlines, optional/extra semicolons and multiple statements of the form
  `document.forms[0].submit()` or `document.forms["id-or-name"].submit()`
  (single/double quotes), resolving numeric indexes in document order and
  string keys against form id/name, with an 8-submit cap and all-or-nothing
  rejection of malformed/unsupported expressions. `browser` runs this shim at
  the end of both `browser_init` and `browser_load_document` after layout and
  CRustScript load events; each target uses the existing `submit_form(...,
  NULL, ...)` path, reusing PRF1 GET/POST encoding, relative action resolution,
  submit events, pending requests, redirects and URL-only history. Unsupported
  expressions are logged (`jdfc1 onload: ...`) and ignored. `tests/test_form.c`
  covers the exact PHP loading-page pattern (hidden POST fields + relative
  `generate.php`), whitespace/quotes/multiple statements, id and name lookup,
  GET via `browser_commit_document`, repeat-load behavior and malformed
  expressions; all 23 suites pass host normal/`NAVINET_DMFM_GUARD=1` and the
  cross-compiled `test_form` passes on device. Device fixture verified
  `loading.php` onload auto-submitting `prompt=a+%26+b&size=512` to
  `generate.php` and rendering the generated result (see `docs/DEVICE.md`).
- BCI1 bounded HTTP cookies: `src/net/cookie.{c,h}` implements a fixed
  in-memory jar in `struct net_ctx` (`NET_COOKIE_MAX` 16 entries, bounded
  host/path/name/value; host-only, Path matching, Secure only over HTTPS,
  `Max-Age<=0` deletion, duplicate replacement, invalid names/values rejected,
  `Cookie` header capped at `NET_COOKIE_HEADER_MAX`). `http.c` parses every
  `Set-Cookie` response header in `do_request` before redirect handling (so
  session cookies from a 302 are available to the next redirect hop), builds a
  matching `Cookie:` request header, and includes it in request sizing for both
  GET and POST. Cookies persist for the `net_ctx`/app-run lifetime across page
  loads, forms, redirects and image fetches; there is no disk persistence or
  Domain attribute support. `tests/test_http.c` adds loopback tests for
  `302 + Set-Cookie` redirects (PHP `generate.php -> result.php` pattern),
  later-request persistence, path scoping, Secure suppression over HTTP,
  replacement, `Max-Age=0` deletion, invalid/oversized values and jar/header
  bounds; loopback child now listens before announcing its port to avoid a
  device scheduling race. Live target verification against
  `http://<lan-test-host>:9000`: root form POST -> `loading.php` JDFC1 onload ->
  POST `generate.php` -> 302 `result.php` carrying `PHPSESSID` -> `Stable
  Diffusion Result` HTML with generated image fetched/decoded (64x64) on both
  host and Miyoo Mini Plus; cross-compiled `test_http`/`test_form` and a live
  probe passed on-device. All 23 host suites pass normal/guard.
- NNTT1 timeout tweak: top-level HTTP request timeout default raised from 30 s
  to 180 s in `main.c` and `http.c` (`DEFAULT_TIMEOUT_MS`); image/external
  script fetches keep explicit 15 s opts. `main.c` usage/arg parser adds
  `--timeout MS` (positive validation) alongside `NAVINET_TIMEOUT_MS`. Timeout
  errors now include the configured limit (`timed out after 180 s`,
  `TLS handshake timed out after ...`, connect timeout formatting; sub-second
  limits show ms) via `format_timeout_ms`/`stream_set_timeout_error`.
  `tests/test_http.c` adds a delayed loopback response test: 400 ms delay with
  100 ms timeout fails with `timed out after 100 ms`, while 200 ms delay with
  1 s timeout succeeds. Verified against the live PHP target with LORA prompt
  `[ZhengILLUS:0.75] a highly detailed cyberpunk city at night, neon
  reflections, cinematic lighting` at 768x768, 35 steps (curl measured ~29.9 s,
  right at the old 30 s limit): host and device probes succeed with the new
  180 s default, result page and 768x768 generated image load; all 23 host
  suites pass normal/guard.
- DLI1 file downloads: `src/net/download.{c,h}` handles the default
  `/mnt/SDCARD/NaviNetDownloads` directory (override `NAVINET_DOWNLOAD_DIR`),
  recursive directory creation, `Content-Disposition`/percent-decoded URL
  filename selection with MIME fallback, sanitization (path separators/control
  chars/FAT-forbidden chars, traversal protection, length cap), collision suffixes
  (`name-1.ext`), `.part` temp writes + atomic rename and `Download complete`
  result documents. `http.c` adds `http_response_policy` / `http_request_ex`
  header-decision and streaming body callbacks (memory buffering unchanged for
  HTML/text/images/scripts, streaming for downloads), captures/frees
  `Content-Disposition`, and uses the same cookie/redirect/TLS/timeout path.
  `loader.c` adds `download_url_request` (forced manual GET download with
  metadata result) and routes automatic downloads in `load_request_document`
  based on status/content type: HTML/XHTML and existing `text/*` (including
  `text/plain`) still render in memory; `Content-Disposition: attachment` and
  other MIME types (PDF/video/octet-stream/etc.; supported image MIME types
  moved to JPBV1 viewer) stream to file; status >=400 produces error pages with
  no file. Download cap is 64 MiB enforced in
  the sink; failures/truncation remove temp files. `browser` adds manual
  download flag to `browser_request`, public `browser_show_status`,
  `SELECT + Y` handling before the address editor (pointer over inline
  `OP_IMAGE` targets that image URL, otherwise current `doc->url`; internal
  `navinet://` pages rejected) and `main.c` performs manual downloads while
  staying on the current page (`Downloading...` then `Saved: <name> (<bytes>)`
  or `Download failed: ...`). `tests/test_http.c` covers filename picker,
  automatic image download, text/html and text/plain non-download behavior,
  Content-Disposition attachment, 404 no file, redirect+cookie download,
  chunked/duplicate suffix, truncated cleanup, >2MB streamed payload, manual
  forced download and HTTP error; `tests/test_browser.c` covers SELECT+Y page,
  inline image target, plain Y still opening editor and internal-page rejection.
  All 24 host suites pass normal/`NAVINET_DMFM_GUARD=1`; cross-compiled
  `test_http`/`test_browser`/`test_form` and a live device harness verified
  default-dir downloads (see `docs/DEVICE.md`).
- JPBV1 image viewer: `struct document` gains `viewer_image`; `loader.c`
  recognizes decodable `image/jpeg`/`image/png`/`image/gif`/`image/bmp`
  responses (plus missing-content-type image probe fallback) and decodes them
  into an image-viewer document instead of DLI1 download/plain text, while
  `Content-Disposition: attachment` and other non-text types still use DLI1
  downloads and decode failures become error documents. `browser` gains
  `struct image_viewer_state` (`active/overlay/fit/image/zoom_percent/
  fit_percent/pan_x/pan_y`), viewer sync on document load/init, fit/100 toggle,
  preset 10–800% zoom preserving focal point, clamped pan, 1.5 MP cap inherited
  from `image_decode`, full-viewport nearest-neighbour render with clip/crop,
  hidden pointer/scrollbar, and status/top-bar viewer info. Controls: D-pad pan
  (hold accelerates), SELECT+D-pad 32 px, L1/R1 vertical pan, L2/R2 zoom
  out/in, A Fit↔100%, B closes inline overlay or Back, SELECT+Y DLI1 saves
  viewed image, START reloads direct image URL, Y editor, MENU home. `A` on an
  inline image without a link opens an overlay and preserves page scroll;
  direct image URLs remain normal history documents. Existing inline image
  layout/rendering is unchanged. Tests: new `tests/test_image_view.c` (24th
  suite) covers direct JPEG/PNG/GIF/BMP loader/viewer docs, malformed image
  errors, attachment still downloading, fit/100/zoom/pan/render pixel checks,
  held D-pad pan/clamping, inline overlay open/close/scroll restoration,
  SELECT+Y download and direct viewer START/B history; DLI1 tests updated for
  non-image download types. All 24 host suites pass normal/
  `NAVINET_DMFM_GUARD=1`; cross-compiled tests and a live device harness
  verified the target generated image in viewer (see `docs/DEVICE.md`).
- ODP1 offline device pages: `src/net/offline_pages.{c,h}` adds the
  `/mnt/SDCARD/NaviNetPages` root (override `NAVINET_PAGES_DIR`), strict
  `navinet://pages/...` URL→path mapping (query/fragment stripped, percent
  decoding per segment, rejection of `..`/backslash/control/overlong paths,
  `realpath` containment against the canonical root including symlink escapes)
  and bounded DMFM file reads. `loader.c` adds `load_offline_url_document`:
  `.html/.htm/.xhtml` parse with the offline URL as base and local
  image/external-CRustScript loading, `.txt` renders as plain text, JPEG/
  PNG/GIF/BMP direct navigation opens JPBV1 viewer metadata, directory URLs
  canonicalize with a trailing slash and prefer `index.html`/`index.htm` or
  generate a sorted (capped 256) listing with parent/URL-encoded links and
  directory suffixes; unknown types show an error document. `html_parse.c`
  accepts `navinet://pages` URLs for `<img src>`, `<script SRC>` and `<base>`;
  image/script loaders resolve offline assets from disk with existing
  1.5 MB/1.5 MP/8 MB image and 64 KB/8-script limits (HTTP assets keep the
  existing network path). `main.c` dispatches `navinet://pages/...` without
  initializing TLS/net; `launch.sh` creates `/mnt/SDCARD/NaviNetPages`.
  `browser.c` allows GET form actions on offline pages while rejecting POST
  (`Offline pages do not support POST`), and allows bookmarking
  `navinet://pages/...` URLs. `tests/test_offline_pages.c` (25th suite) creates
  a self-contained temp tree and covers path mapping/traversal/symlink escape,
  offline HTML base-relative links, local BMP image decode, external `.crs`
  execution, plain text, direct offline JPBV1 image, percent-encoded names,
  index.html/listings/link encoding, unsupported types, offline GET/POST forms
  and offline bookmarking. All 25 host suites pass normal/
  `NAVINET_DMFM_GUARD=1`; cross-compiled `test_offline_pages` passed on-device
  and device autoshots verified index, listing and viewer pages (see
  `docs/DEVICE.md`).
- CRS4 CRustScript timers: free-function intrinsics `set_timeout(ms: i32,
  callback: fn() -> ()) -> i32`, `set_interval(ms: i32, callback: fn() -> ())
  -> i32` and `clear_timer(id: i32)` are checked alongside `str()` in
  `crs_check.c`/`crs_compile.c`, and route through free-function host methods
  (a `free_function` flag keeps them out of Document/Element method lookup).
  `crs_host` owns a bounded per-page timer list (`CRS_HOST_TIMER_MAX` 32,
  callbacks promoted into the page arena like `Element.on` handlers, timer
  nodes freed with the host); `crs_runtime_tick` runs due timers earliest-first
  (creation-order ties) using browser monotonic time, capped by
  `CRS_TIMER_TICK_MAX` 16 callbacks per tick. Timeouts clamp negative delays to
  0 and fire asynchronously on the next tick; intervals clamp to a 1 ms delay
  and reschedule from current tick time with no catch-up storms. One-shot
  timers are removed before invocation, `clear_timer` ignores unknown IDs and
  works from callbacks, and a callback runtime error disables its timer.
  `browser_set_clock` synchronizes script time from main/`browser_handle_key`/
  `browser_tick`; `browser_dispatch_script_timers` runs on every `browser_tick`
  (including while editing/viewing), relayouts on DOM mutation, and updates
  playground console/status. Playground adds a Timers sample (timeout,
  interval, `clear_timer`). `tests/test_crs4.c` (26th suite) covers compile
  diagnostics/type checks/shadowing, deterministic timeout/interval scheduling,
  cancellation/ordering/zero-delay/per-tick cap, timer limit and callback
  errors, DOM mutation with shared event/timer captures, navigation cleanup,
  timers while editing, and the playground sample; passes normal and
  `NAVINET_DMFM_GUARD=1`. Cross-compiled `test_crs4` passed on-device and a
  device screenshot harness showed timer-updated DOM text (see
  `docs/DEVICE.md`).
- GT text race demo: `tests/fixtures/gt_text_race.html` is a standalone
  offline page with external CRustScript `tests/fixtures/gt_text_race.crs`
  (5 cars, 5 laps, 12 sectors/lap) that auto-starts a 3-tick text lights
  countdown and uses a 250 ms interval timer
  plus a 13 s stop timeout to simulate a Gran Turismo-style race. It exercises
  functions (`fmt_time`/`two_digit`), mutable arrays for lap/progress/best
  state, `Vec<i32>` bubble-sorted standings, `Vec<String>` rolling event log,
  `Option<i32>` fastest-car tracking, lap/fastest/lead-change/finish events,
  and `get_element_by_id().set_text()` updates to
  status/clock/standings/fastest/log blocks. Originally deterministic with an
  LCG; CRS5 rewrote it to use `rand::rng()` (`random_range`, `random_bool`,
  `random`) so every page load produces a different race outcome. Verified on
  host normal/`NAVINET_DMFM_GUARD=1` and on device
  (`/mnt/SDCARD/NaviNetPages/gt_text_race.html`).
- CRS5 CRustScript native `rand`: `src/script/crs_rand.{c,h}` implements a
  non-cryptographic SplitMix64 generator seeded from monotonic clock + PID +
  process counter, with unbiased rejection sampling for integer ranges,
  `[0.0,1.0)` float draws, probability validation, and integer/float range
  validation. New `Rng` and `Range<T>` types/values (`CRS_VAL_RNG`,
  `CRS_VAL_RANGE`) support page-arena promotion so captured RNG state persists
  across timer/event callbacks. Lexer/parser add `..`/`..=` tokens, range
  expressions, `Rng`/`Range<T>` type names, and `let mut` declaration syntax
  (alongside existing `mut`). Checker supports `rand::rng() -> Rng`,
  mutating `Rng` methods `random_range(Range<i32>|Range<f64>)`,
  `random() -> f64`, and `random_bool(f64) -> bool`, with diagnostics for
  immutable bindings, mixed/non-numeric range bounds, wrong args/types and
  invalid ranges/probabilities at runtime. Compiler/VM add
  `CRS_OP_MAKE_RANGE` and RNG static/builtin method IDs; `crs_heap` promotes
  RNG/range values. Playground adds a Random sample. `tests/test_crs5.c`
  (27th suite) covers diagnostics/type annotations, inclusive/exclusive/negative
  and float ranges, `random()`/`random_bool` invariant and distribution checks,
  empty-range/probability errors, independent `rand::rng()` instances, RNG
  state persistence in timer callbacks with DMFM cleanup, randomized race
  fixture repeat-load differences, and playground sample; passes normal,
  `NAVINET_DMFM_GUARD=1`, and on-device. `tests/fixtures/gt_text_race.html`
  now loads its script externally from `tests/fixtures/gt_text_race.crs` and
  uses `rand::rng()` for pace rolls, 5% slipstream boosts and start flavor
  messages, producing a different race each load.
- CRS6 terminal windows through the CRustScript DOM + playground section:
  `doc_element_sync_terminal()` promotes a `DIV` whose `CLASS` contains the
  `terminal` token to `BLOCK_TERMINAL` (detached or attached), initializes
  detached child-list arenas, and is called from `crs_host` `set_attribute`.
  For terminal elements, `set_text()`/`get_text()` read/write
  `terminal_title` without disturbing body children, and `append_child()`
  inserts children into the terminal body. Playground gains a "Custom HTML
  Windows" section with the supported HTML snippet (`div.terminal`,
  `.term-bar`, `.term-title`, `.window-body`), a live static Motif window
  (`html-window`/`html-window-body`), a `window-demo-target` container, and a
  `windows` sample that updates the HTML window and creates a new terminal
  window via `create_element("DIV")`, `set_attribute("CLASS", "terminal")`,
  `set_text(title)`, and `append_child`. `tests/test_crs.c` covers parsed
  terminal title/body updates, DOM-created terminal blocks/children and the
  playground windows sample/layout windows. Live desktop playground check
  confirmed the section, updated HTML window and CRustScript-created window;
  all 31 host suites pass normal and `NAVINET_DMFM_GUARD=1`.
- CRS7 playground script handoff outside the URL: playground form submission
  no longer encodes the textarea into a GET query. `browser` owns a DMFM
  `pending_playground_source` buffer (up to `CRS_SOURCE_MAX` 64 KB) set by
  `submit_form()` after extracting the `code` textarea and requesting the short
  URL `navinet://playground?run=1`; sources over 64 KB are rejected with
  `Script exceeds 64 KB limit`. `browser_pending_playground_source()` /
  `browser_clear_pending_playground_source()` hand the source to
  `session.c`, which calls `playground_page_document_with_source(query, source)`
  (compat wrapper `playground_page_document(query)` retained). Pending source is
  cleared on new navigation, browser free, and after consuming; sample links
  continue using short query parameters. `tests/test_crs.c` covers form submit
  via `browser_session_navigate`, a >900-byte script regression, and 64 KB
  rejection. Desktop verification reran the Custom HTML Windows sample from the
  playground form and confirmed source/console preservation; all 31 host suites
  pass normal and `NAVINET_DMFM_GUARD=1`.
- VSR1 Vim/Neovim CRustScript syntax: shared Vimscript runtime tree under
  `editors/vim/` (`ftdetect/crustscript.vim` maps `*.crs` to
  `filetype=crustscript`; `ftplugin/crustscript.vim` sets commentstring;
  `syntax/crustscript.vim` highlights `//` and `/* */` comments, strings/chars
  with escapes, decimal/float/exponent numbers, keywords, booleans/constructors,
  built-in types (`Vec`/`Map`/`Option`/`Result`/`Iterator`/`Rng`/`Range`),
  globals/builtins (`document`, `rand`, `str`, timers), function definitions/
  calls via `fn` nextgroup, `.method` calls, `vec!`, `_` wildcard, `..`/`..=`
  ranges and operators/delimiters, linked to standard highlight groups. Works
  in Vim 8+ and Neovim without tree-sitter; `editors/README.md` documents
  runtimepath/install steps and `docs/CRUSTSCRIPT.md` is the full language
  syntax/builtin reference. Verified headlessly in Neovim: `gt_text_race.crs`
  and a token-coverage fixture detected as `crustscript` with expected groups
  and no syntax errors.
- RNT1 release notes/checksum tooling: `scripts/release-notes.sh` (bash +
  POSIX/mawk-compatible `awk`) reads `VERSION` from `Makefile` (or `--version`,
  normalizing a leading `v`), accepts `--zip` (default
  `dist/NaviNet-<VERSION>.zip`), validates zip integrity with `unzip -tq`,
  hashes with `sha256sum`, writes standard `sha256sum -c` checksum output to
  `dist/NaviNet-v<version>-SHA256SUMS.txt`, verifies with `sha256sum -c`, and
  generates `dist/NaviNet-v<version>.md`. AWK extracts host OS
  (`/etc/os-release`), host glibc (`ldd --version`), archive/binary sizes and
  concise Highlights from README `## Features` bold titles; generated notes
  contain title, Downloads, SHA-256 verification (with expected `: OK`),
  Requirements, Highlights, Build details and a `## Release checklist` suffix
  with Tag/Release title only. `Makefile dist` now builds
  `dist/NaviNet-$(VERSION).zip` (removing legacy `dist/NaviNet.zip` and old
  versioned outputs), invokes `scripts/release-notes.sh`, and adds a
  `release-notes` target for regeneration. Verified via `make dist`,
  `bash -n`, `sha256sum -c dist/NaviNet-v0.1.0-SHA256SUMS.txt` (`OK`), markdown
  section/12-highlight checks, and script help/missing-zip failure paths.
- RNT2 release changelog: `scripts/release-notes.sh` now emits a
  `## Changes since <baseline>` section after Highlights. Baseline resolution:
  explicit `--since REF` override, otherwise the latest prior `v*` tag merged
  into HEAD excluding the current `v<VERSION>` tag (if no prior tag exists the
  section is omitted); tags `v0.1.0` (at 0.1.0 release commit) and `v0.2.2`
  (at 0.2.2 release commit) anchor current/future notes. The changelog lists
  non-merge commit subjects, filtering out `Release ...`, `Docs:...`,
  `*: document ...`, `*: record ...`, and commits whose changed paths are
  documentation-only (`README.md`, `AGENTS.md`, `LICENSE`, `docs/*`,
  `app/licenses/*`, `*.md`). `git` and `mktemp` are required; temp changelog
  file cleaned via trap. Verified `make release-notes` generated
  `dist/NaviNet-v0.2.2.md` with Changes since v0.1.0, checksum/zip verification
  still passes, `--since` override/empty-baseline/invalid-ref paths work, and
  the 0.2.2 zip hash is unchanged.
- Sunset Brass icon + chrome logo: `scripts/make-icon.py` defaults to the
  chosen `sunset` variant (`Beacon — Sunset Brass`: 37x37 pixel grid scaled 2x
  nearest to 74x74, transparent chamfered corners, magenta/violet sunset
  frame and reflections, flattened pedestal surf under the pillar feet) and
  retains the other test variants behind `--variant`. `make icon` now writes
  `app/icon.png`, generated `src/ui/chrome_logo_data.h` (13x13 logical ->
  26x26 `chrome_logo_pixels` in 0xAARRGGBB), and `docs/logo.png` (296x296
  nearest-neighbour README preview). `ui/browser.c` `draw_top_bar` blits the
  mini logo at (5,2) via `canvas_blit_image`, replacing the old 22x22
  chrome-accent rectangle and `"N"` glyph; CHROME_TOP 30, title/arrow/
  address-field positions and theme behavior are unchanged. README header now
  centers `docs/logo.png` with caption `Sunset Brass — NaviNet launcher emblem`
  directly beneath it and the centered tagline below. All README screenshots
  were refreshed showing the new chrome logo: `start.png` (default start
  page), `themes-fonts.png` (Dracula + ProggyClean CE on local
  `utf8_nerd.html` served at 127.0.0.1:8765), and `retro-page.png` (Default
  theme + ProggyClean CE on live `https://mentalnet.xyz/hobby.php` so Nerd
  glyphs render). Verified with host 27 suites, device `make shot`, and README
  image-link checks.
- ADP1 direct-to-arena HTML parser: removed Gumbo (`third_party/gumbo`,
  `scripts/fetch-gumbo.sh`, Makefile objects/rules and packaged license) and
  replaced it with first-party HTML 3.2 parsing. `src/doc/arena.{c,h}` adds a
  DMFM-checked chunk/bump arena embedded in `struct document` (8 MB default
  limit, 4 KB initial chunks doubling to 64 KB; large requests get dedicated
  chunks) with `doc_arena_alloc/calloc/strdup_len`, `doc_arena_allocated_bytes`
  and `doc_arena_peak_bytes`. `doc_create` initializes the arena; document
  strings, blocks/block arrays/runs, tables/rows/cells, images, forms/
  controls/options, DOM elements/attrs/scripts arrays and strings allocate from
  it. Standalone `table_create`/`form_create`/`image_create` remain DMFM
  fallbacks; decoded image pixel buffers stay individual DMFM blocks and are
  freed by `image_free` before `doc_arena_free`. `doc_free` frees standalone
  pieces/pixels then releases arena chunks in one pass; script DOM mutations
  (`set_text`, attributes, attach/remove) reset arena pointers without freeing
  old arena memory.
  `src/html/html_tokenizer.{c,h}` implements a bounded pull tokenizer (tag/
  attribute buffers, attr pool capped by parser, 8 KB text chunks, rawtext/
  RCDATA modes for script/style/title/textarea, HTML5 named entity table
  generated into `src/html/html_entities.c`, numeric refs + Windows-1252
  mapping). `src/html/html_parse.c` is a direct builder using a fixed 160-frame
  stack with overflow suppression, auto-closing for paragraphs/list items/
  headings/table cells+rows/options, table structural levels (caption/
  sections/rows/cells), form/control/select/button/textarea/image handling,
  style stack, DOM element/attribute metadata, inline/external CRustScript
  ordering (head and body), `body onload`, global `<base>` pre-scan, body
  colors/onload and malformed/non-UTF-8-safe recovery. Parser hard caps:
  depth 160, 32768 blocks, 4096 table rows, 32768 table cells, 256 images,
  256 forms, 4096 elements, 128 scripts, 64 attrs/tag, 65 KB attr pool, plus
  the 8 MB document arena cap. `tests/test_html_arena.c` (29th suite) covers
  1200-paragraph arena storage/cleanup, entity/base/title/body attrs, implicit
  p/li/table/option closing, controls/DOM metadata, images, script order,
  depth/attr/script/image/large-text/8 MB arena limits and 400 deterministic
  malformed-document fuzz cases. All 29 host suites pass normal and
  `NAVINET_DMFM_GUARD=1` (test_dmfm toggles guard mode itself). Host
  measurements: 1200 paragraphs use ~1.49 MB of document arena with <64 live
  DMFM blocks (chunks + doc) instead of thousands of per-node blocks; start
  page document arena ~127 KB (28 DMFM blocks at peak). Device deploy and
  autoshots verified start/tables/forms/utf8 fixtures and a 110 KB 1200-
  paragraph page (see `docs/DEVICE.md`). After ADP1: `build/arm/navinet` ~8.4
  MB unstripped, `app/navinet` ~3.9 MB stripped, release zip under 2 MB.
- LDR1 cooperative responsive loading: `src/platform/stackless.h` provides
  Protothreads-style Duff's-device continuation macros (`SL_BEGIN`,
  `SL_WAIT_FD`, `SL_PAUSE`, `SL_AWAIT`, `SL_END`) with no threads and no
  allocation per resume. Every coroutine keeps all cross-yield state in its
  frame struct; waits propagate a fd/events/monotonic deadline or a run-again
  hint to the driver. `src/net/http.c` now implements HTTP/1.1 GET/POST as an
  incremental `http_job`: nonblocking connect, nonblocking mbedTLS BIO
  callbacks (`WANT_READ`/`WANT_WRITE` yields), incremental buffered headers and
  chunked/content-length/EOF body parsing, redirects/cookies/streaming
  callbacks/caps/timeouts/error formatting preserved. Existing
  `http_request_ex`/`http_get`/`http_post` remain sync wrappers that pump the
  same job with blocking `poll`, so all prior HTTP tests exercise the
  incremental core.
  `src/net/loader.c` adds stackless `page_load_job` and `download_job` frames;
  `load_request_document`/`download_url_request` stay synchronous wrappers.
  Page jobs preserve phase order (HTML fetch/decode/parse, sequential inline
  images within the 20-fetch/8 MB budgets, sequential external scripts within
  64 KB/8 caps) and yield to the main loop during every network wait and
  streaming write; image decode/parse remain bounded synchronous phases.
  Offline image/script reads and internal/offline page loads stay synchronous.
  Main loop (`src/main.c`) runs one foreground network job at a time with a
  4 ms step budget, polling input plus the job wait fd/deadline at frame cadence
  (30 Hz) so keys/timers/rendering continue during loads; new navigation cancels
  and supersedes old jobs and autoshot pumps jobs to completion.
  `SELECT + START` cancels page loading (commits a non-partial “Loading
  stopped” retry page using the original nav mode) or a manual download
  (aborts `.part`). Back while loading cancels and reloads the origin history
  entry; reload/image-toggle/manual-download keys are suppressed while loading
  to avoid losing the original history mode. `browser` gains persistent
  activity/label state plus `browser_set_activity`/`browser_take_stop_request`;
  the status bar shows loading/downloading with cancel hint, and manual new
  navigation cancels an active download. Asynchronous aborts free child HTTP,
  TLS/fd, partial response, document arena and download sink/temp files;
  `NAVINET_DMFM_GUARD=1` checks cleanup. `tests/test_async_load.c` (30th suite)
  covers continuation/wait propagation with no DMFM allocation, incremental
  HTTP, page asset ordering, manual download success and download/page
  auto-download cancellation cleanup (including `.part` and zero dir residue),
  DMFM baseline restoration and browser activity/stop/Back behavior. Host 30 suites pass normal and
  `NAVINET_DMFM_GUARD=1`; host async-URL and HTTPS `example.com` TLS 1.3
  autoshots exit 0 with `live=0`; host FIFO-input slow-load harness stops and
  quits in ~0.42 s while the server delays 5 s. On-device verification: async
  device page autoshot (~0.77 s, VmHWM 4164 KB, live=0), 5 s delayed-page
  FIFO interaction test stopped at 0.35 s and quit at 0.86 s total with
  VmHWM 4212 KB and `live=0`; Hacker News item 50971112 (232 KB, 159 comments)
  autoshot succeeded in ~10–14 s (20 sequential TLS image fetches, including
  9 `s.gif`; VmHWM 7204 KB, DMFM peak 222 blocks/4.86 MB, live=0 and clean
  screenshot). Residual limits: libc `getaddrinfo()` is still a blocking call,
  HTML parse/layout/image decode are synchronous bounded phases, progressive
  page reveal is not implemented, and offline/internal loads are still
  synchronous. Device notes and release sizes are in `docs/DEVICE.md`.
- DESKTOP1 Linux/Motif desktop port: added a separate `make desktop` target
  (`build/desktop/navinet`, system `-lXm -lXt -lX11 -lXext`, desktop objects in
  `build/desktop/obj`, ARM/Miyoo build and dynamic deps unchanged). Extracted
  navigation/loading/download orchestration from `src/main.c` into
  `src/ui/session.{c,h}` (`browser_session_init/free/navigate/download/stop/
  step/pump_sync/active_kind/wait_task`) shared by the device main and desktop
  frontend; device `main.c` now drives the session and the Red Onion async-page
  autoshot regression passed with DMFM `live=0`.
  `src/ui/browser.{c,h}` gained desktop mode (`browser_init_desktop`,
  `browser_set_viewport_size`) which renders page content only (no mobile
  chrome/pointer/OSK; mobile damage helpers gated) plus coordinate desktop APIs:
  mouse move/click/scroll, inline text/password/textarea editing with a blinking
  caret, click-to-position, mouse drag selection (`browser_inline_edit_drag_to`),
  UTF-8 editing, selection/clipboard helpers, internal
  single-line/textarea scrolling, Tab/Enter/Esc/commit/cancel, select option,
  history/back/forward/reload/home/navigate, bookmark/images/text-size, manual
  download, find set/next/close/count/current/query, viewer zoom/fit/pan/close,
  chrome/status/URL/title/history accessors. Desktop click focuses fields inline
  (no edit dialog); the shared inline editor also powers the Miyoo block-cursor
  and selection workflow (MSCI1).
  `tests/test_desktop.c` (31st suite) covers page-only rendering, link click
  requests, inline editing/caret/click-drag selection/password/textarea/scroll/
  commit/cancel/blink, select option, scrolling, resize relayout, find, text-size and
  controller/session navigation; host 31 suites pass normal and
  `NAVINET_DMFM_GUARD=1`. Inline drawing uses translated viewport `screen_y`
  (not raw page `op->y`), so textarea/text/caret/selection remain aligned when
  the page is scrolled; a regression test covers scrolled textarea rendering,
  click-to-caret after scroll and page scroll while active.
  `src/desktop/` implements the Motif frontend: `desktop_controller.{c,h}`
  (platform-independent actions/sync), `motif_ui.{c,h}` (menu bar File/Edit/View/
  Go/NaviNet/Help, classic icon toolbar Back/Forward/Reload/Home/Search/Start/
  Bookmarks/Download/Stop/Security/Settings, editable location field with
  history dropdown, personal toolbar, `XmDrawingArea` page + Motif scrollbar,
  status/security bar, native Find/edit/select/About/Security/Controls dialogs,
  Xt 30 Hz timer + `XtAppAddInput`/timeout job pumping, mouse/wheel/keyboard
  shortcuts, resize relayout), `x11_surface.{c,h}` (DMFM canvas → XImage direct
  32-bit TrueColor fast path + conversion fallback), `icons.{c,h}` (original
  24×24 Xlib-drawn icons/NaviNet emblem, no Netscape assets), and `main.c`
  (CLI/version/help, XDG defaults for data/downloads/pages and CA lookup).
  Desktop defaults: `NAVINET_DATA_DIR` or `$XDG_DATA_HOME/navinet` (fallback
  `~/.local/share/navinet`), `NAVINET_DOWNLOAD_DIR` or
  `~/Downloads/NaviNet`, `NAVINET_PAGES_DIR` or `<data>/pages`; CA from
  `NAVINET_CA_BUNDLE`, `app/res/cacert.pem`, `res/cacert.pem`, executable-relative
  `res/cacert.pem`/`../share/navinet/cacert.pem`, or `<data>/cacert.pem`.
  `make desktop` also copies `app/res/cacert.pem` to
  `build/desktop/res/cacert.pem`; desktop CA lookup checks `NAVINET_CA_BUNDLE`,
  `<exe>/res/cacert.pem`, executable-relative repo/share paths, cwd
  `app/res`/`res`, then `<data>/cacert.pem` (fixes HTTPS/image failures when
  launched outside the repo root, including FrogFind article images on HTTPS
  hosts). Desktop clipboard support: `src/desktop/clipboard.{c,h}` owns/requests
  X11 CLIPBOARD, Motif text fields/dialogs support Ctrl+C/X/V/A, Edit menu has
  Cut/Copy/Paste/Select All, and browser desktop selection APIs
  (`browser_desktop_selection_begin/update/clear/select_all/active/text`) add
  click-drag page text selection with canvas highlighting and text extraction.
  Motif chrome follows the active NaviNet theme: `browser_theme_index()` lets
  `motif_ui` detect theme changes, `ui_apply_theme` maps `chrome_bg`/`bg2`/
  `text`/`dim`/`accent`/`field_*`/`scroll_*` colors to Motif widget resources
  recursively (menus, toolbar, personal bar, fields, scrollbar, status and
  dialogs), and regenerates toolbar icons/logo against the new background. The
  top-right logo is now the 26×26 Sunset Brass `chrome_logo_pixels` from
  `src/ui/chrome_logo_data.h` alpha-composited by `desktop_logo_create` in
  `icons.c` (the drawn N icon was removed). Verified default, Dracula and
  Gruvbox Light themes plus runtime theme-link switching without restart.
  `test_desktop` covers page selection/all/clear and desktop APIs. Verified
  HTTPS inline BMP/JPEG/PNG/GIF images and direct PNG viewer using a local TLS
  fixture, TLS 1.3 to `example.com` launched from `/tmp` with no env, and
  clipboard exchange with an external X11 client (page selection Ctrl+C,
  external Ctrl+V into location, location Ctrl+C retrieved externally).
  Desktop dependencies are system Motif 2.3/X11 only (not bundled in release
  zip). Verified on Debian 13/Xorg with Motif 2.3.8: `make desktop` warning-
  clean, `--version` 0.2.0, X11 screenshots of start page and a local HTTP page
  with image/external `.crs`/forms/links; XTest interactions verified link
  navigation, Back, select popup, checkbox/submit query, find highlights/count,
  Download to XDG dir, and 640×480 resize relayout. Desktop limitations: no printing, clipboard copy cap ~200 KB, same
  bounded HTML 3.2/CSS-free engine limits, offline/internal loads synchronous;
  details in `docs/DESKTOP.md` and screenshot `docs/desktop.png`.
- TERM5 Motif window-menu glyph: refactored terminal
  `draw_terminal_options_glyph()` to `draw_terminal_windowmenu_glyph()` and
  `TERM_BUTTON_OPTIONS` to `TERM_BUTTON_WINDOWMENU`. The left title-bar control
  now draws the accurate Motif mwm Window Menu mark: one centered horizontal
  bar/rule (8x2 on normal 18x18 controls, scaled from the inner well, 1px high
  on compact controls) in `theme->button_fg`, replacing the three stacked
  hamburger bars. `test_render` verifies the single centered bar's exact bounds,
  width/height, well containment and existing nested-bevel/theme/title checks.
  Live badge-gallery verification confirmed the Window Menu bar and all 29
  images loaded.
- TERM4 pure-geometry mwm controls: terminal window Minimize and Maximize
  controls are now drawn strictly as nested beveled rectangles with no font
  glyph or bitmap dependency. `layout_window_button_well()`,
  `layout_window_maximize_inner_size()` and
  `layout_window_minimize_inner_size()` scale centered inner squares from the
  button box: Minimize renders a tiny centered raised square/dot (4x4 on normal
  18x18 controls), Maximize a larger centered raised square (8x8), each with a
  clean matte collar between the outer button housing and the inner square.
  `draw_terminal_beveled_square()` draws theme-derived light top/left and dark
  bottom/right bevel lines around a `button_bg` face and includes a pressed
  polarity/1px shift parameter reserved for future interactivity; decorative
  controls render the raised state only. The left control initially kept its
  three stacked vector bars (refined to the Motif horizontal Window Menu bar
  in TERM5). `test_render` checks exact inner-square geometry, collar/bevel
  polarity, strict well containment, Nerd-font independence, title/truncation
  and theme colors; `test_layout` checks the inner-size helpers. Live
  badge-gallery verification confirmed the nested-bevel controls and all 29
  images loaded.
- TERM3 mwm-style terminal chrome (controls later refined by TERM4): terminal
  windows now render a chiseled Motif
  `mwm` frame with a 1px dark outer perimeter, 2px beveled resize matte, diagonal
  corner resize-grip seams, title-bar highlight/fill/shadow/crease stack, and
  theme-derived highlight/shadow colors mixed from existing `ui_theme` fields.
  Controls are square 18x18 (clamped by `layout_window_button_size()` to the
  title fill band) with 1px border + 2px bevels and icons clipped to the inner
  well: Options/Window Menu (three vector bars) on the left, centered drag-rail
  title with 1px drop shadow and UTF-8-safe ellipsis truncation, and Minimize
  (low thick bar) + Maximize (Nerd `U+F51D` double-line frame when available,
  vector hollow square with thicker top bar fallback) on the right. The old
  decorative close button is gone; controls remain decorative. Layout uses
  shared `layout_window_title_fill_height()`, `layout_window_button_bevel()`,
  `layout_window_button_inset()` and `layout_window_button_y()` helpers with
  `LAYOUT_WINDOW_BORDER 3` and `LAYOUT_WINDOW_TITLE_BEVEL`/`CREASE`.
  `test_layout` checks title/button geometry; `test_render` checks mwm
  surfaces/bevels, theme colors, Options/Minimize/Maximize shapes, Nerd vs
  vector maximize glyph, strict well containment, centered title and ellipsis
  truncation. Live badge-gallery verification confirmed the redesign and all
  29 images loaded.
- TERM2 terminal button chrome (superseded by TERM3): initially made terminal
  window controls square 14x14 `layout_window_button_size()` boxes with
  ink-metric centered, clipped icons and a Nerd `U+F51D` maximize glyph/vector
  fallback. `test_render` checks icon pixels stay inside each button for default
  and Nerd font families and checks default/Dracula theme chrome colors.
- TERM1 terminal windows: `html_parse.c` detects `<div class="terminal">`
  (whitespace-separated class tokens), creates `BLOCK_TERMINAL` blocks with an
  arena-owned `terminal_title` and child blocks from `.window-body`, captures
  `.term-title` text while ignoring `.win-controls`/`.win-btn`, and treats
  `.window-body` as a transparent body container. Layout adds `OP_WINDOW`
  geometry constants and `layout_terminal()`, measuring children first, then
  emitting window chrome behind padded child content; measure-only and minmax
  paths account for terminal padding/title width. `browser.c` draws
  theme-derived Motif chrome (beveled frame, title bar, body panel and three
  decorative minimize/maximize/close buttons) and leaves child text/images/links
  on normal ops so find/selection/hover/image animation keep working.
  `test_html_arena` covers parsing/title/ignored controls/DOM/fallback divs,
  `test_layout` covers OP_WINDOW geometry and child placement, and
  `test_render` covers default/Dracula theme pixels. Live desktop verification
  on mentalnet.xyz/badge-gallery.html showed the badge wall in a Motif window
  with all 29 image entries loaded.
- DIB1 dynamic image budgeting: removed the `IMAGE_MAX_FETCHES` 20-image
  fetch cap from both synchronous and cooperative page image loaders so
  image-heavy pages (e.g. mentalnet.xyz/badge-gallery.html with 29 images) load
  all entries up to the parser's structural `HTML_MAX_IMAGES` limit. Loaders now
  enforce a page-wide `IMAGE_DOWNLOAD_BUDGET` (16 MB raw image bytes) alongside
  the existing 8 MB `IMAGE_DECODED_BUDGET` and per-image 1.5 MB download cap,
  logging download/decoded budget failures. `test_stream_image` covers 100
  distinct offline images loading with no count cutoff, the 16 MB raw download
  budget stopping later images, and the 8 MB decoded budget stopping later
  images; `test_async_load` covers a cooperative HTTP page with 25 images.
- AGIF1 animated GIF support: `struct image` now owns optional `image_frame`
  arrays (`pixels` + `delay_ms`), animation playback fields (`current_frame`,
  `loop_count` where 0 is infinite, `loops_done`, `next_frame_at`, `animated`,
  `animation_done`) and `image_decoded_bytes()`/`image_animation_tick()`/
  `image_unload()`. `image_gif.c` decodes bounded multi-frame GIFs with per-frame
  delays, transparency, local palettes, frame offsets/interlacing, disposal
  1/2/3 compositing, and `NETSCAPE2.0` loop metadata, capped at 64 frames / 8 MB
  decoded frames (extra frames stop cleanly; single-frame GIFs keep the old
  path). Loaders count animated bytes against the 8 MB page image budget;
  `browser_tick()` advances visible document images in page, desktop and viewer
  paths and damages image ops/viewer viewport. `test_stream_image` covers
  animation decode, disposal/transparency/interlace, loop timing/stop, frame and
  byte caps, truncated cleanup, offline loader frames, inline/desktop/viewer
  animation ticks and incremental render equivalence.
- MSCI4 OSK viewport and X-delete selection: while the OSK is open,
  `browser_sync_viewport_for_osk()` reserves `OSK_PANEL_H` so `viewport_h`
  becomes the visible page area above the keyboard and restores the full height
  on close, updating `max_scroll`/scroll clamping. Inline fields scroll into
  view above the OSK (`inline_edit_scroll_into_view()`, called on OSK open and
  after caret/line updates); tall textareas keep the active caret line visible.
  In inline selection mode, X deletes highlighted text (including newlines) and
  keeps the edit/selection mode active with a collapsed cursor; X with no
  selection and MENU still cancel/abort. `test_form` covers viewport
  shrink/restore, field scroll-into-view, tall-textarea caret visibility, X
  deletion for textarea/single-line fields, no-selection X cancel and MENU
  cancel; `test_render` covers viewport height transitions and incremental
  redraw equivalence for address/find/form OSK editing.
- MSCI3 block-cursor paste: R1 now pastes the in-app clipboard in block-cursor
  mode as well as selection mode. With a collapsed block cursor (anchor ==
  cursor), paste inserts at the exact byte cursor position, including after
  START-inserted newlines and D-pad movement; in selection mode it replaces the
  selected range. Pasted newlines follow textarea line-cache/rendering rules and
  single-line fields keep newline-to-space sanitization. `test_form` covers
  empty-clipboard status, paste after a newline, multi-line clipboard paste,
  line-cache/cursor positions and single-line paste at the block cursor.
- KF2 OSK layout/bindings: row 0 now has 11 keys (`1..0` + `DEL` to the right
  of `0`) with slightly narrower keys, while rows 1-4 keep 10 keys;
  `osk_row_cols()` and row-aware bounds/navigation/damage handle the layout,
  and `struct osk_key.backspace` drives the DEL key for both inline fields and
  address/find buffers. While the OSK is open, B confirms/goes/searches (done),
  START inserts a newline in textarea fields (no-op for single-line fields and
  address/find), and X/MENU cancels. Form-field OSK editing no longer shows the
  duplicate single-line top-bar edit box; text/caret/selection and newlines
  render in the page inline field, while address editing keeps the top-bar
  field and find keeps its box. Status hints and `test_browser`/`test_form`/
  `test_find`/`test_render` were updated; render tests verify the top bar stays
  on the page URL during form OSK editing.
- MSCI1 Miyoo inline field selection/clipboard: generalized the desktop inline
  editor (`inline_edit_*` state/helpers and `browser_inline_edit_*` APIs) into
  the shared form-field editor for text/password/textarea controls. On Miyoo,
  A on a field begins inline block-cursor mode at the pointer (no OSK yet);
  D-pad moves the cursor, A opens the OSK, B commits, and X/MENU cancels.
  Holding A for 2 seconds enters modal selection mode: D-pad extends the
  selection, L1 copies to a bounded in-app clipboard (`INLINE_CLIPBOARD_MAX`
  64 KB, persists across page loads, freed in `browser_free`), R1 pastes
  replacing a selection or inserting at the cursor, and B exits to block-cursor
  mode. Opening the OSK preserves the selection for replacement; OSK
  typing/space/backspace and L1/R1 operate on the shared inline buffer, with
  password masking, wrapped textarea scrolling, caret blink and viewport-space
  rendering. Desktop behavior is unchanged. `test_form` covers hold timing,
  selection copy/paste, empty clipboard, selection replacement, cross-field
  paste, textarea selection + OSK replacement, commit/cancel and DMFM cleanup;
  `test_render` covers incremental damage equivalence for block-cursor,
  selection-mode and OSK rendering. All 31 host suites pass normal and
  `NAVINET_DMFM_GUARD=1`; clean host/ARM/desktop/package builds. MSCI2 makes the
  hold-A threshold the `INLINE_EDIT_HOLD_SELECT_SEC` constant in
  `src/ui/browser.c` (default 2.0 s, used by `inline_edit_tick`) and lets START
  insert a newline in block-cursor mode for textarea fields; selection-mode
  START and single-line field START are no-ops. `test_form` covers block-cursor
  newline insertion, line-cache splitting, D-pad movement across new lines,
  rendered line rows, `%0A` form encoding, selection-mode no-op and single-line
  no-op behavior.
- SDI1 streaming/downsampling images: removed `stb_image` and replaced it with
  first-party row-pipeline codecs plus statically linked vendored libraries.
  `src/image/image.h` keeps natural `src_width`/`src_height`, adds decoded
  `pixel_width`/`pixel_height` (renderer/viewer blits use pixel dimensions;
  layout, aspect ratio and viewer coordinates use natural dimensions), caps
  natural dimensions at 4096 and decoded targets at 1.5 MP for viewer/model
  `image_decode()` calls or 640×480 / 640*480 px for `image_decode_inline()`.
  `image_plan_size` preserves aspect with nearest-neighbour top-left row/column
  mapping (`image_source_to_dest`/`image_store_row`); `image_probe` checks
  header/natural dimensions only (natural images >1.5 MP are accepted and
  decoded down to the target). Loader inline image paths use
  `image_decode_inline` and budget planned decoded bytes; direct image
  documents/viewer still use `image_decode` with the 1.5 MP cap.
  Codecs: `image_jpeg.c` uses libjpeg-turbo C-only decoder sources (8/12/16
  wrappers needed by libjpeg-turbo 3.2.2) with DCT scaling `scale_num/8`
  (baseline rounds up, progressive rounds down to bound output memory),
  nearest-neighbour residual downsample, setjmp/longjmp error manager and
  `JWRN_JPEG_EOF` truncation rejection; progressive scans also estimate the
  natural-resolution libjpeg coefficient array from the component block grid
  before decoding and reject buffers over a hard 10 MiB bound (returning
  "JPEG is too large") so oversized progressive images cannot exhaust device
  RAM. `src/image/jpeg_dmfm_mem.c` replaces `jmemnobs.c` with DMFM allocators.
  `image_png.c` drives spng progressive scanline decode
  (`SPNG_FMT_RGBA8|SPNG_DECODE_TRNS`), DMFM allocator callbacks,
  bounded chunk/image limits and Adam7 per-pass inverse sampling;
  `image_gif.c` implements first-frame GIF87a/89a LZW/GCE transparency/
  interlace/background/palette decoding; `image_bmp.c` implements 12/40/52/56/
  108/124 headers, 1/4/8/16/24/32 bpp, palettes, bitfield masks, top-down rows
  and alpha-all-zero normalization. zlib 1.4 (inflate+deflate symbols for
  spng's single object) is vendored; `spng`/`zlib` allocations route through
  spng's DMFM allocator struct. Makefile adds host/ARM vendor objects and
  `test_stream_image` (28th suite). Fixtures under `tests/fixtures/stream/`
  cover baseline and 1200×900 4:4:4 progressive JPEG success, a 2000×1500
  progressive JPEG rejected before coefficient allocation, >1.5 MP PNG
  natural images, Adam7/palette+tRNS/16-bit PNG, interlaced/transparent/
  256-color GIF and large/paletted/top-down-alpha/16-bit BMP plus truncated
  streams and DMFM live-byte/peak checks; all host suites pass normal and
  `NAVINET_DMFM_GUARD=1` (test_dmfm itself is designed to toggle guard mode).
  Device deploy and autoshots verified the start page, inline huge PNG/
  progressive JPEG and direct huge PNG/large progressive viewer plus the
  oversized progressive rejection path (see `docs/DEVICE.md`).
- A `struct block` can also carry `table` pointer (`BLOCK_TABLE`); `doc_free`
  frees nested block lists and tables recursively.
- Network fetch is synchronous with a 180 s default per-hop deadline (NNTT1;
  image/script fetches 15 s) and a 2 MB page-body cap; DLI1 file downloads
  stream up to 64 MiB.
- HTML parsing is first-party (ADP1); mbedTLS uses the NaviNet user config
  above. After ADP1/SDI1/LDR1 `build/arm/navinet` is ~8.5 MB unstripped and
  `app/navinet` ~3.9 MB stripped (font bitmap data dominates rodata, plus
  static codec code); release zip remains under 2 MB. Peak RAM is bounded by
  the 8 MB document arena, 8 MB page image budget, 1.5 MP viewer target (6 MB)
  and codec row/progressive working sets.
- Project license: GNU GPLv3 (`LICENSE`; packaged in
  `app/licenses/NaviNet-GPL-3.0.txt`). Bundled third-party components are
  GPLv3-compatible and documented in `THIRD_PARTY.md` / `app/licenses/`.

