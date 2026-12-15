# NaviNet

A small, from-scratch web browser for the **Miyoo Mini Plus** running
**OnionOS 4.4**. It targets the retro web: HTML 3.2 pages with tables, images,
forms, and presentational markup. No JavaScript, no modern CSS engine, no SDL.

```
  640x480 fbdev ──► 180° dirty-rect blit
        ▲
   gamepad evdev ──► virtual pointer + QWERTY on-screen keyboard
        ▲
   Gumbo HTML5 DOM ──► NaviNet block/run model ──► line layout ──► display list
        ▲
   HTTP/1.1 + mbedTLS 3.6 (TLS 1.2/1.3) + bundled CA roots
```

## Status

**M3: Gumbo HTML parsing, rich text layout, clickable links, and history.**
The app starts on the built-in start page; press **Y** to enter an address, or
move the pointer onto a link and press **A**.

**M4 is complete:** 4a (recursive block lists, image/form runs, float-aware
layout), 4b (real image loading), 4c (real table layout), 4d (interactive
forms + GET submission) and 4e (bookmarks + generated start page) are done.
Images are fetched and decoded with stb_image (PNG/GIF/JPEG/BMP), laid out
inline or as left/right floats with text wrapping, support `width`/`height`/
`hspace`/`vspace`/`border`/`align`, link-click images, and fall back to
`[alt]`/`[image]` text when missing, failed, oversized, or disabled
(**SELECT+X** toggles images and reloads; persisted in `data/settings.txt`).
Tables use a real grid layout with `colspan`/`rowspan`, captions, borders,
padding/spacing, alignment, table/cell backgrounds, width attributes and
nested tables. Forms render and accept pointer input for text/password/
textarea fields, checkboxes, radios, selects, submit/reset/button controls and
GET submission. **SELECT+A** toggles a bookmark for the current page
(`data/bookmarks.txt`); the generated start page (`navinet://start`) offers a
FrogFind GET search and lists saved bookmarks and quick links.

**M5 is in progress:** 5a (dirty-rect rendering, partial framebuffer presents
and scroll-shifting backbuffer redraws), 5b (measure-only table height
passing / layout efficiency), 5c (trimmed client-only mbedTLS config +
stripped release binary) and 5d (Compact/Normal/Large text sizes and
fit-to-width checks) are done. Remaining M5 work is packaging and device soak
(5e).

What works:

- **HTML parsing:** vendored Gumbo 0.10.1 (HTML5-tolerant) DOM converted into
  NaviNet's block/run model. Handles headings, paragraphs, divs, block
  containers, lists, pre/listing/xmp, horizontal rules, `<center>`, line
  breaks, bold/strong, small, code/tt/kbd/samp/var, underline (`u`/`ins`),
  `<font color/size>`, body `bgcolor`/`text`/`link`, links and `<base href>`.
  Scripts, styles, iframes/objects/media and unsupported controls are skipped
  or simplified; `<form>` controls are built as interactive form controls.
  Malformed markup is handled by Gumbo.
- **Links, bookmarks & history:** link targets are resolved against the page
  URL/`<base>` and scheme-checked. Hovering a link outlines it and shows the
  target URL in the status bar; **A** opens it. **B** goes back, **SELECT+B**
  goes forward (up to 32 history entries), **START** reloads, **MENU** returns
  home. **SELECT+A** toggles a bookmark for the current http/https page (with
  status feedback), persisted as `url<TAB>title` lines in
  `<NAVINET_DATA_DIR or data>/bookmarks.txt` (deduplicated, capped at 64,
  atomic writes, titles sanitized).
- **Start page:** generated at `navinet://start` with a FrogFind search form
  (`GET http://frogfind.com/?q=...`), saved bookmarks as clickable links (or a
  hint when empty), quick links (FrogFind, Hacker News, Example, info.cern.ch)
  and bookmark hints.
- **Networking (M2):** URL parsing/normalisation (bare hosts default to
  `https://`), DNS, HTTP/1.1 GET, redirects, chunked bodies, 2 MB page cap,
  per-hop timeouts, loading and error pages.
- **TLS:** vendored mbedTLS 3.6.2 with a NaviNet-specific client-only config
  (`src/net/mbedtls_navinet_config.h`), bundled Mozilla CA root store
  (`app/res/cacert.pem`, 113 roots, loaded manually from PEM), SNI, hostname
  verification, TLS 1.2 and TLS 1.3. Unused DTLS/server/PKCS/legacy-cipher/
  write modules are disabled; the packaged binary is stripped to ~739 KB
  (from ~3.7 MB unstripped). `--insecure` exists for debugging only.
- **Text & encoding:** Terminus bitmap fonts (8×16, 12×24, 16×32; regular and
  bold), UTF-8 with Latin-1/Windows-1252 fallback, entity decoding via Gumbo.
- **Images:** PNG, GIF (first frame), JPEG and BMP via vendored stb_image.
  Relative `src` URLs are fetched after the HTML with a 1.5 MB download cap,
  1.5 MP per image, 20 images per page and an 8 MB decoded budget. Inline
  images are baseline aligned; `align=left/right` floats wrap text; `width`/
  `height` scale (fit-to-width for oversized images), `border` draws a 1 px
  frame, `alt` shows when an image cannot be loaded or is disabled.
- **Tables:** real table layout with `colspan`/`rowspan` (clamped), captions,
  `border` (1 px grid when > 0), `cellpadding` (default 1), `cellspacing`
  (default 2), `width` in pixels or percent clamped to the content width,
  table/cell `align` and `bgcolor`, cell `valign`, and nested tables. Cell
  content is a full block list (paragraphs, lists, pre, images, nested
  tables). Column widths use min/max content measurement; rows account for
  rowspans; cells without colour inherit the table background.
- **Text size:** **L2/R2** cycles page content between Compact (8×16 faces),
  Normal (12×24 body, 16×32 H1) and Large (16×32 body, 12×24 captions), using
  the existing Terminus faces without pixel scaling. The selected preset is
  persisted as `text_size=0/1/2` in `data/settings.txt` alongside `images=`,
  triggers immediate relayout, and scales form-control sizing; images, tables
  and controls remain clamped to the content width in all presets.
- **Forms:** text, password, hidden, checkbox, radio, select, textarea,
  submit, reset, button and image controls. Hovering a control highlights it
  and explains the action in the status bar; **A** edits text fields via the
  on-screen keyboard, toggles checkboxes, selects radios, cycles select options,
  presses buttons, and resets or submits forms. GET submission builds an
  `application/x-www-form-urlencoded` query (spaces as `+`, reserved bytes
  percent-encoded), resolves relative or missing `action` attributes against
  the page URL, replaces any existing query, skips disabled/unchecked/unused
  controls, and navigates to the result. POST forms show an unsupported
  message instead of navigating. Disabled controls are ignored and styled
  dimmed; passwords are masked in both the field and edit bar.
- **On-screen keyboard:** 10-column D-pad keyboard with a QWERTY letter layer,
  symbols layer, one-shot shift, caret movement, backspace, shortcut keys,
  and a horizontal-scrolling edit field (also used for form text fields).
- **Rendering:** wrapping viewport, scrollbar, pointer acceleration, edge
  scrolling, idle redraw suppression, body/font colors, hover outlines.
  Damage-tracked partial redraws clip every layer to dirty rectangles and use
  partial `fb_present_rect` blits for pointer/hover/status/OSK/form updates.
  Scrolling shifts the content backbuffer and redraws only exposed bands,
  the scrollbar and pointer instead of repainting all visible ops; host tests
  verify incremental output matches a full redraw pixel-for-pixel.
- **Layout efficiency:** table cell height measurement uses a measure-only
  layout pass (`out == NULL`, no draw-op allocation) and skips redundant final
  cell layout during measurement. Large nested/spanned tables are covered by
  a stress test; a 300-row / 48 KB nested table renders on device at ~6.0 MB
  `VmHWM`.

Still to come in M5: packaging polish and device soak (M5e).

Known limits: no JavaScript or author CSS; table `border` thickness is drawn
as a 1 px grid, table/cell `nowrap` and row-level align attributes are not
implemented, and table layout uses an intrinsic-width estimator; forms are
GET-only (POST shows an unsupported message), `<select>` cycles options rather
than opening a popup, multi-select/file inputs and image-submit coordinates are
not implemented; images have no SVG or animated GIF support; only Latin-1
glyphs are in the bitmap fonts (other Unicode shows `?`); gzip responses,
cookies and POST are not implemented; link clicks for `mailto:`/`javascript:`
and other unsupported schemes are non-clickable.

The roadmap is in [`docs/PLAN.md`](docs/PLAN.md); device quirks are in
[`docs/DEVICE.md`](docs/DEVICE.md).

## Build

```sh
make fetch-toolchain   # GCC 8.3 / glibc 2.28 into .toolchain/ (pinned SHA-256)
make                   # cross-compiles build/arm/navinet
make test-host         # native unit tests + 180° blit check
make package           # copies the stripped ARM binary into app/
```

Host-only preview (no device or framebuffer needed):

```sh
make host-smoke        # builds and renders build/host/screen.png
NAVINET_FB=build/host/fb.raw NAVINET_AUTOSHOT=1 \
  NAVINET_URL=https://example.com NAVINET_SHOT=build/host/example.ppm \
  build/host/navinet
```

Vendored dependencies:

- **Gumbo 0.10.1** under `third_party/gumbo/` (Apache-2.0); `make fetch-gumbo`
  re-downloads the pinned tarball.
- **mbedTLS 3.6.2** under `third_party/mbedtls/` (Apache-2.0); `make
  fetch-mbedtls` refreshes it.
- **stb_image v2.34** under `third_party/stb/` (public domain/MIT); `make
  fetch-stb` refreshes it.
- **Terminus 4.49.1** glyphs generated into `src/text/fonts_data.c`; `make
  fonts` regenerates them.
- **CA bundle:** `app/res/cacert.pem` (Mozilla bundle via curl.se).

## Install and run

The device is reachable over SSH (see `AGENTS.md`).

```sh
make deploy            # copies app/ (binary, res/, licenses/) to /mnt/SDCARD/App/NaviNet
make run               # runs via SSH with MainUI suspended; SELECT+MENU quits
make shot              # autoshot of the start page → build/shot/shot.png
NAVINET_URL=https://example.com make shot   # autoshot of a live page
make dist              # dist/NaviNet.zip
```

Useful runtime options (`navinet --help`): `--url URL` / `NAVINET_URL`,
`--shot PATH`, `--autoshot`, `--scroll N`, `--test-pattern`,
`--insecure` / `NAVINET_INSECURE=1`, `--no-rotate`, and env
`NAVINET_CA_BUNDLE`, `NAVINET_FB`, `NAVINET_INPUT`, `NAVINET_TIMEOUT_MS`,
`NAVINET_SHOW_OSK`.

## Controls

**Browsing**

| Button | Action |
|---|---|
| D-pad | Move pointer (accelerates while held); hovering a link shows its URL |
| A | Open link / activate form control under pointer |
| B | Back |
| SELECT + B | Forward |
| L1 / R1 | Scroll up / down (hold repeats) |
| SELECT + L1 / R1 | Page up / down |
| SELECT + D-pad up/down | Scroll 32 px |
| Y or X | Open the address bar and on-screen keyboard |
| SELECT + A | Add/remove bookmark for the current page |
| SELECT + X | Toggle image loading on/off and reload the page |
| START | Reload current URL |
| MENU | Start page (`navinet://start`) |
| SELECT + MENU | Quit |
| L2 / R2 | Decrease / increase page text size (Compact / Normal / Large) |

Moving the pointer near the top/bottom of the viewport auto-scrolls.

**On-screen keyboard**

| Button | Action |
|---|---|
| D-pad | Select key |
| A | Type selected key / toggle SHIFT |
| B | Backspace |
| Y | Space |
| START | Go to typed address (or finish editing a form field) |
| SELECT | One-shot Shift |
| L1 / R1 | Move caret left / right |
| L2 / R2 | Switch letters / symbols layer |
| X or MENU | Cancel address or form field edit |

## Architecture

- `src/net/url.*`: RFC-3986-style parsing, normalisation and resolution.
- `src/net/charset.*`: Content-Type/meta charset detection and UTF-8 fallback.
- `src/net/http.*`: sockets, DNS, HTTP/1.1, chunked decoding, redirects,
  timeouts, TLS via mbedTLS, CA verification; `mbedtls_navinet_config.h` holds
  the client-only mbedTLS overrides.
- `src/net/loader.*`: response → document (HTML, plain text, error/loading
  pages).
- `src/html/html_parse.*`: Gumbo DOM → block/run document, style state (bold,
  small, code, underline, font color/size), body colors, link resolution, base
  href, title.
- `src/html/color.*`: HTML color parsing (`#rgb`, `#rrggbb`, names).
- `src/doc/`: recursive `block_list` document tree (blocks can hold child block
  lists), runs for text/images/form controls, table/row/cell models, owned
  text/URLs/images/forms.
- `src/layout/`: recursive block layout, table grid/column/row layout, float
  context for left/right images, line breaking, draw ops (`OP_TEXT`, `OP_RECT`,
  `OP_HLINE`, `OP_IMAGE`, `OP_CONTROL`).
- `src/image/`: image data model, stb_image wrapper (`image_probe`/
  `image_decode`, 4096 max dimension, 1.5 MP cap), and loader-side fetching.
- `src/form/`: form/control model, option selection, defaults/reset, display
  helpers and `application/x-www-form-urlencoded` GET query encoding.
- `src/text/`: bitmap fonts and UTF-8.
- `src/ui/bookmarks.*`: persistent `bookmarks.txt` load/toggle/save list.
- `src/ui/start_page.*`: generated start page with FrogFind search form,
  bookmarks list and quick links.
- `src/ui/storage.*`: shared `NAVINET_DATA_DIR`/`data` path helpers.
- `src/ui/osk.*`: keyboard layers and labels; `src/ui/browser.c`: chrome, OSK,
  editing, pointer/hover hit-testing, history, navigation requests, SELECT+A
  bookmark toggle.

## Device notes

- The panel is mounted 180° rotated; the logical backbuffer is rotated when
  blitted. `vi.yoffset` may be 0 or 480; the blit honours it.
- Buttons are raw evdev (A=space, B=leftctrl, X=leftshift, Y=leftalt,
  SELECT=rightctrl, START=enter, MENU=esc). `keymon` keeps working.
- Apps live in `/mnt/SDCARD/App/<name>/`; NaviNet ships `res/cacert.pem` and
  `licenses/` inside its folder.
- Device measurements (M5d): example.com / news.ycombinator.com negotiate
  TLS 1.3; a local OpenSSL TLS 1.2 server connects via `--insecure` on host and
  device; FrogFind HTTP search works. The generated start page renders on
  device in Compact, Normal and Large presets (seeded via `settings.txt`);
  host tests verify fit-to-width behavior for forms, images and tables in all
  presets. The packaged stripped `app/navinet` is ~739 KB (under the 2 MB
  budget) while `build/arm/navinet` stays unstripped (~3.7 MB) for debugging.
  Hacker News idle RSS remains ~4.1 MB with ~0 CPU when idle.

## Third-party

- Toolchain: [shauninman/miyoomini-toolchain-buildroot](https://github.com/shauninman/miyoomini-toolchain-buildroot) v0.0.3 (GCC 8.3, glibc 2.28).
- [Gumbo](https://github.com/google/gumbo-parser) 0.10.1 (Apache-2.0), vendored.
- [mbedTLS](https://www.trustedfirmware.org/projects/mbed-tls/) 3.6.2 (Apache-2.0), vendored.
- [Terminus](https://terminus-font.sourceforge.net/) 4.49.1 (SIL OFL 1.1).
- CA root bundle from [curl.se/ca](https://curl.se/ca/) (Mozilla, MPL-2.0).
- stb_image v2.34 is vendored under `third_party/stb/`. See `THIRD_PARTY.md`.

## License

TBD for the project as a whole; third-party licenses are listed in
`THIRD_PARTY.md`. NaviNet's original code is intended to be permissive.
