# NaviNet plan

A from-scratch graphical browser for the Miyoo Mini Plus / OnionOS. It targets
HTML 3.2: headings, paragraphs, lists, tables, images, forms, colors and the
presentational attributes of the era. No JavaScript. Minimal CSS comes later.

## Architecture

```
evdev ──► input ──► browser state (history, pointer, viewport)
                         │ URL / form
                         ▼
                 net: URL → DNS → HTTP/1.1 → TLS (mbedTLS)
                         │ UTF-8 HTML
                         ▼
                 first-party HTML 3.2 pull tokenizer/parser → document arena tree
                         ▼
                 style: UA defaults + HTML presentational hints
                         ▼
                 layout: block flow, inline line boxes, floats, tables
                         ▼
                 display list ──► canvas ──► backbuffer ──180°──► /dev/fb0
```

Design constraints:

- Single-threaded event loop; network reads, asset fetches and downloads use
  stackless cooperative tasks and an I/O poll driver, keeping the UI responsive
  without threads. The Linux/Motif desktop frontend shares the browser core and
  uses native Motif chrome plus the same page canvas engine.
- Framebuffer is 640×480×32bpp XRGB, panel mounted upside down. Keep a logical
  backbuffer, rotate dirty rectangles when blitting.
- Raw evdev, no input grab, so OnionOS `keymon` hotkeys keep working.
- Arena allocation per page; free everything on navigation. Hard caps on page
  bytes, nodes, images and document height.
- No SDL and no device shared libraries beyond libc/libm.
- Virtual pointer navigation (NetSurf-inspired): D-pad moves the pointer, A
  clicks, B goes back; shoulder buttons scroll; Y opens the address bar/OSK.
- On-screen keyboard for URLs and form fields.

## HTML 3.2 scope

Blocks: `html head title body p div center blockquote address pre h1-h6 hr ul ol
dl li dt dd table caption tr th td form`.

Inline: `a img br font b i u tt big small strike s em strong cite code kbd samp
var sub sup`.

Attributes: `body bgcolor/text/link/vlink/background`, `font color/size/face`,
`align`, `width/height`, `border`, `cellpadding/cellspacing`, `colspan/rowspan`,
`hspace/vspace`, `alt`, `start/type`.

Text: HTML 3.2 entities, numeric entities, `&nbsp;`, whitespace collapsing,
`<pre>`.

Charsets: UTF-8, ISO-8859-1, Windows-1252, detected from the HTTP header or a
`meta` tag, converted to UTF-8 before the parser sees it.

Links: relative resolution, `<base>`, fragments/anchors.

Images: GIF (first frame)/PNG/JPEG/BMP via streaming bounded decoders (libjpeg-turbo, spng/zlib, custom GIF/BMP), `alt` fallback, width/height,
left/right floats, fit-to-width, images on/off.

Tables: auto layout, colspan/rowspan, border/cellspacing/cellpadding,
alignment, bgcolor, nested tables. The parser treats `thead/tbody/tfoot` as
transparent containers and recovers implicit rows/cells.

Forms: rendered and interactive; text/password/radio/checkbox/select/textarea,
submit/reset/button controls, on-screen keyboard editing, GET submission with
URL-encoded query building (POST not supported, shown as a message).

Bookmarks/start page: SELECT+A toggles the current http(s) page in
`data/bookmarks.txt`; `navinet://start` is generated with a FrogFind GET search
form, saved bookmark links and quick links.

HTTP: GET/POST, redirects, chunked transfer, content-type charset, timeouts,
size caps, TLS with a bundled CA root store and hostname verification;
cooperative incremental transfers keep input, timers and rendering live.

Out of scope for v0.1: JavaScript, frames, applets/objects, CSS layout,
HTTP/2, authentication, media, tabs, SVG, progressive page reveal.

## Milestones

| # | Status | Deliverable |
|---|---|---|
| 0 | done | Scaffolding, pinned toolchain, fb/input/canvas bring-up, deploy/shot scripts, Apps entry |
| 1 | done | Terminus bitmap font pipeline, text, wrapping, clipping, scrolling viewport, chrome, pointer |
| 2 | done | URL/HTTP/TLS (mbedTLS 3.6.2 + CA bundle), error/loading pages, OSK, HTML-to-text view |
| 3 | done | HTML parser (Gumbo initially; replaced by ADP1 direct arena parser), block/run style resolution (colors, links, headings/lists/pre/hr), pointer hit-testing, history |
| 4 | done | Images with floats/alt, tables with spans, forms + GET submission, bookmarks, start page — 4a foundation + 4b images + 4c tables + 4d forms + 4e bookmarks/start page |
| 5 | done | Performance/memory tuning, smaller TLS build, text sizes, fit-to-width, packaging, device soak — 5a rendering/scroll shift, 5b measure-only layout, 5c trimmed mbedTLS/stripped binary, 5d text sizes/fit-to-width, 5e packaging/GPLv3/soak |
| 6 | done | Start-page settings, terminal color themes (page + chrome), selectable Terminus/Nerd font families, BMP UTF-8/Nerd glyph coverage |
| 7 | optional | Minimal CSS subset, gzip, cookies, POST, meta-refresh, downloads |
| 8 | done | 0.2: SDI1 bounded streaming image codecs + ADP1 direct-to-arena HTML parser replacing Gumbo |
| 9 | done | 0.2.0: LDR1 responsive cooperative loading — stackless task macros, incremental HTTP, async page/script/image/download jobs, cancel and superseded navigation |
| 10 | done | DESKTOP1 Linux/Motif desktop port — shared session extraction, desktop browser APIs, Motif chrome/toolbars/dialogs, X11 page surface, cooperative loading, forms/find/downloads, CA packaging/TLS+image verification, clipboard and page selection, Sunset Brass logo and theme-aware Motif chrome, inline caret/selection editing with mouse drag selection |
| 11 | done | MSCI1 Miyoo inline field selection and clipboard — shared inline form editor, pointer-positioned block cursor, hold-A selection mode, D-pad selection, L1 copy/R1 paste, bounded in-app clipboard |
| 12 | done | MSCI2 inline hold constant and block-cursor textarea newline — configurable `INLINE_EDIT_HOLD_SELECT_SEC` threshold, START newline in textarea block-cursor mode |
| 13 | done | KF2 OSK layout and bindings — 11-key top row with DEL, B done/go/find, START textarea newline while typing, remove duplicate form-field top-bar edit view |
| 14 | done | MSCI3 block-cursor paste — R1 pastes at the inline block cursor in both block-cursor and selection modes, following newlines and cursor movement |
| 15 | done | MSCI4 OSK viewport and X-delete selection — reserve viewport above OSK, scroll active field/caret into view, X deletes highlighted selection in selection mode |
| 16 | done | AGIF1 animated GIF support — bounded multi-frame GIF decode (disposal, transparency, loops), loader budget accounting, page/desktop/viewer animation ticks |
| 17 | done | DIB1 dynamic image budgeting — remove image fetch-count cap; page-wide 16 MB raw image download budget + 8 MB decoded budget |
| 18 | done | TERM1 terminal div windows — parse div.terminal/term-bar/term-title/window-body, render theme-aware Motif window chrome around child content |
| 19 | done | TERM2 terminal window button glyphs — square clipped controls, ink-metric centering, Nerd U+F51D maximize glyph with vector fallback |
| 20 | done | TERM3 mwm-style terminal chrome — beveled resize matte, left Options button, centered truncated title rail, right Minimize/Maximize controls |
| 21 | done | TERM4 pure-geometry mwm controls — nested beveled inner squares for Minimize (tiny dot) and Maximize (larger boss), no glyphs/bitmaps |
| 22 | done | TERM5 Motif window-menu glyph — rename options glyph helper, replace hamburger bars with one centered horizontal Window Menu bar |
| 23 | done | CRS6 terminal windows via CRustScript DOM + Custom HTML Windows playground section — class=terminal DIVs, title/body manipulation, live HTML and CRustScript-created windows |
| 24 | done | CRS7 playground script handoff outside the URL — browser-memory source up to 64 KB, short run URL, session override, long-script and limit tests |
| 25 | done | RNT2 release-note changelog — `--since`/previous `v*` tag baseline, filtered feature/fix commit list since v0.1.0, v0.1.0/v0.2.2 anchor tags |

## Planned controls

| Input | Action |
|---|---|
| D-pad | Move pointer (accelerates while held) |
| A | Click link / control / submit |
| B | Back |
| X | Show/hide on-screen keyboard |
| Y | Focus address bar and open keyboard |
| L1 / R1 | Scroll under pointer |
| SELECT + L1 / R1 | Page up/down |
| SELECT + A | Toggle bookmark for current page |
| SELECT + D-pad | Scroll without moving pointer |
| START | Reload |
| SELECT + START | Stop loading / cancel active download |
| MENU | Start page |
| SELECT + MENU | Quit |

On-screen keyboard: D-pad selects, A types, DEL (right of 0) backspace, Y space,
B go/done/find, START newline in textareas, SELECT shift, L1/R1 move caret,
L2/R2 switch layer, X/MENU hide.
Form fields: A places the block cursor, D-pad moves it, START inserts a newline
in textareas, R1 pastes at the block cursor, A opens the OSK (page field view
only, scrolled above the keyboard), hold A (`INLINE_EDIT_HOLD_SELECT_SEC`,
default 2 s) enters selection mode (D-pad select, L1 copy, R1 paste, X delete
highlighted text, B exit), B commits the field and X/MENU cancels.

## Text and look

Selectable page families: Terminus bitmap faces (8×16 small, 12×24 body,
16×32 heading, regular + real bold, broad BMP Unicode) plus ProggyClean CE,
BigBlueTermPlus and DepartureMono Nerd Font bitmap families (BMP coverage
including Powerline/PUA icons, synthetic bold). Compact/Normal/Large presets
remap the roles per family. 39 terminal themes from `themes.toml` plus Default
recolor page and browser chrome (header/footer/controls/OSK/scrollbars).

## Budgets

- Startup to start page: < 400 ms.
- Layout of a 100 KB page on device: < 250 ms.
- Scroll redraw: < 16 ms.
- Peak RAM: < 24 MB; page cap 4 MB; image cap 8 MB.
- Binary: < 2 MB through M5; M6 expanded the approved binary budget to 3–4 MB
  for bundled Nerd/Terminus glyph data; after ADP1/SDI1 ~4.0 MB stripped
  (~8.5 MB unstripped) with Gumbo removed and LDR1 cooperative loading.
  Release zip remains < 2 MB.

## Testing

Host renderer writes PPM/PNG fixtures; unit tests cover URL parsing, entities,
tokenizer/tree conversion, line breaking and table sizing. Device smoke tests
run through SSH, with autoshot screenshots and `VmHWM` checks. Site matrix:
example.com, info.cern.ch, Hacker News, lite.duckduckgo.com, wiby.me, 68k.news,
mobile Wikipedia, FrogFind, plus local fixtures for tables
(`tests/fixtures/tables.html`), floats/images
(`tests/fixtures/images.html`), forms (`tests/fixtures/forms.html`) and
malformed HTML. Start-page/bookmark tests use a temporary `NAVINET_DATA_DIR`.
`tests/test_render.c` drives incremental damage redraws through pointer,
scroll, hover, OSK and form interactions and compares the canvas to a full
redraw; a partial `fb_present_rect` test checks rotated/unrotated regions.
`tests/test_table.c` includes a large nested/spanned table stress case to
exercise the measure-only height pass. `tests/test_textsize.c` covers
settings persistence, Compact/Normal/Large font presets, L2/R2 behavior and
fit-to-width bounds across presets; `tests/test_html_arena.c` covers direct
arena HTML parsing, implicit tag recovery, entities/base/DOM/scripts, limits
and malformed-document fuzzing; `tests/test_async_load.c` covers stackless
resume/wait propagation, incremental HTTP, staged page/image/script order,
cooperative downloads, cancellation cleanup and browser stop/Back activity
handling; `tests/test_desktop.c` covers desktop browser APIs, page-only
rendering, desktop interactions and shared controller/session navigation
(31 host suites total). M6 adds `tests/test_theme.c` (theme table,
settings, start-page apply/theme links, color override layout/browser chrome)
and `tests/test_font.c` (UTF-8 sparse glyph lookup, four families, Nerd glyphs
and Terminus fallback, synthetic bold), plus `tests/fixtures/utf8_nerd.html`. M5e device soak ran a 12-URL remote/local
fixture matrix twice (24 loads, all exit 0) plus idle RSS/CPU checks; release
v0.1.0 binary ~739 KB, zip ~486 KB, all within budget.
