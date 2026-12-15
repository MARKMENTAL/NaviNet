# NaviNet

A small, from-scratch web browser for the **Miyoo Mini Plus** running
**OnionOS 4.4**. It targets the retro web: HTML 3.2 pages with tables, images,
forms, and presentational markup. No JavaScript, no modern CSS engine, no SDL.

```
  640x480 fbdev ──► 180° dirty-rect blit
        ▲
   gamepad evdev ──► virtual pointer + on-screen keyboard
        ▲
   HTML → text/block tree ──► line layout ──► display list
        ▲
   HTTP/1.1 + mbedTLS 3.6 (TLS 1.2/1.3) + bundled CA roots
```

## Status

**M2: networking, URL entry / OSK, and an HTML-to-text reader.** The app now
starts on the built-in start page; press **Y** to type an address and **Start**
to go.

What works:

- **Networking:** URL parsing/normalisation (bare hosts default to
  `https://`), DNS via `getaddrinfo`, HTTP/1.1 GET, redirects (up to 5 hops),
  chunked bodies, `Content-Length` and EOF bodies, 2 MB page cap, per-hop
  timeouts, and clear error pages for bad URLs, HTTP 4xx/5xx, network failures
  and certificate errors.
- **TLS:** vendored mbedTLS 3.6.2 with the bundled Mozilla CA root store
  (`app/res/cacert.pem`, 113 roots), SNI, hostname verification, TLS 1.2 and
  TLS 1.3. `--insecure` exists for debugging only.
- **HTML-as-text:** scripts/styles/comments are skipped; headings, paragraphs,
  lists, pre blocks, horizontal rules, `<br>`, image `alt` text and inline
  bold/small/link styling are mapped into NaviNet's document model. Named and
  numeric entities are decoded; charsets fall back from UTF-8 to
  ISO-8859-1/Windows-1252 using HTTP headers or `<meta>`.
- **On-screen keyboard:** 10-column D-pad keyboard with a QWERTY letter layer,
  a symbols layer, one-shot shift, caret movement, backspace,
  `.com/.org/.net/www./https:/http:` shortcuts, and a horizontal-scrolling
  address field. Press **Y** or **X** to open it.
- **Browser flow:** a local "Loading…" page is shown before the blocking fetch;
  START reloads the current URL, MENU returns to the built-in start page, and
  SELECT+MENU quits.
- **Rendering:** Terminus bitmap fonts (8×16, 12×24, 16×32; regular/bold),
  wrapping, scrolling viewport, pointer, scrollbar and chrome from M1. Redraws
  are skipped while idle.

Still to come: clickable links and history (M3, with Gumbo and real layout),
images/tables/forms (M4), and performance/packaging polish (M5). Gzip-encoded
responses are not supported yet (the client requests `identity`); cookies and
POST are not implemented.

The roadmap is in [`docs/PLAN.md`](docs/PLAN.md); device quirks are in
[`docs/DEVICE.md`](docs/DEVICE.md).

## Build

```sh
make fetch-toolchain   # GCC 8.3 / glibc 2.28 into .toolchain/ (pinned SHA-256)
make                   # cross-compiles build/arm/navinet
make test-host         # native unit tests + 180° blit check
make package           # copies the binary into app/
```

Host-only preview (no device or framebuffer needed):

```sh
make host-smoke        # builds and renders build/host/screen.png
NAVINET_FB=build/host/fb.raw NAVINET_AUTOSHOT=1 \
  NAVINET_URL=https://example.com NAVINET_SHOT=build/host/example.ppm \
  build/host/navinet
```

Dependencies:

- **mbedTLS 3.6.2** is vendored under `third_party/mbedtls/` (only `library/`,
  `include/`, `LICENSE`). `make fetch-mbedtls` re-downloads the pinned tarball.
- **Terminus 4.49.1** glyphs are generated into `src/text/fonts_data.c`;
  `make fonts` regenerates it.
- **CA bundle:** `app/res/cacert.pem` (Mozilla bundle via curl.se).

## Install and run

The device is reachable over SSH (see `AGENTS.md`).

```sh
make deploy            # copies app/ (including res/) to /mnt/SDCARD/App/NaviNet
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

The CA bundle is found via `NAVINET_CA_BUNDLE`, then `res/cacert.pem`
(device cwd), then `app/res/cacert.pem` (host run from the repo root).

## Controls

**Browsing**

| Button | Action |
|---|---|
| D-pad | Move pointer (accelerates while held) |
| A | Click placeholder (link hit-testing is M3) |
| B | Back placeholder (history is M3) |
| L1 / R1 | Scroll up / down (hold repeats) |
| SELECT + L1 / R1 | Page up / down |
| SELECT + D-pad up/down | Scroll 32 px |
| Y or X | Open the address bar and on-screen keyboard |
| START | Reload current URL |
| MENU | Start page (`navinet://start`) |
| SELECT + MENU | Quit |
| L2 / R2 | Text size placeholder |

Moving the pointer near the top/bottom of the viewport auto-scrolls.

**On-screen keyboard**

| Button | Action |
|---|---|
| D-pad | Select key |
| A | Type selected key / toggle SHIFT |
| B | Backspace |
| Y | Space |
| START | Go to typed address |
| SELECT | One-shot Shift |
| L1 / R1 | Move caret left / right |
| L2 / R2 | Switch letters / symbols layer |
| X or MENU | Cancel address edit |

## Architecture

- `src/net/url.*`: RFC-3986-style parsing, normalisation and resolution.
- `src/net/charset.*`: Content-Type/meta charset detection and UTF-8 fallback
  from ISO-8859-1/Windows-1252.
- `src/net/http.*`: sockets, DNS, HTTP/1.1, chunked decoding, redirects,
  timeouts, TLS via mbedTLS, CA verification.
- `src/net/loader.*`: response → document (HTML, plain text, error pages,
  loading page).
- `src/html/entities.*`, `src/html/html_text.*`: entity decoder and the
  temporary HTML-to-text parser that builds the existing block/run model.
- `src/ui/osk.*`: keyboard layers and labels; `src/ui/browser.c`: chrome, OSK,
  editing state, navigation requests, pointer/scroll state.
- `src/doc/`, `src/layout/`, `src/text/`: M1 document/layout/font engine.

The network fetch is synchronous with a 30 s per-hop deadline (configurable
with `NAVINET_TIMEOUT_MS`). The loading page is presented before blocking so
the screen shows progress; input/cancel during a load is not handled yet.

## Device notes

- The panel is mounted 180° rotated; the logical backbuffer is rotated when
  blitted. `vi.yoffset` may be 0 or 480; the blit honours it.
- Buttons are raw evdev (A=space, B=leftctrl, X=leftshift, Y=leftalt,
  SELECT=rightctrl, START=enter, MENU=esc). `keymon` keeps working.
- Apps live in `/mnt/SDCARD/App/<name>/`; NaviNet ships `res/cacert.pem` and
  `licenses/` inside its folder.
- Device measurements (M2): example.com over TLS 1.3 in ~1 s including startup;
  Hacker News page loaded, ~3.3 MB RSS while idle, ~0 CPU when idle.

## Third-party

- Toolchain: [shauninman/miyoomini-toolchain-buildroot](https://github.com/shauninman/miyoomini-toolchain-buildroot) v0.0.3 (GCC 8.3, glibc 2.28).
- [mbedTLS](https://www.trustedfirmware.org/projects/mbed-tls/) 3.6.2 (Apache-2.0), vendored.
- [Terminus](https://terminus-font.sourceforge.net/) 4.49.1 (SIL OFL 1.1).
- CA root bundle from [curl.se/ca](https://curl.se/ca/) (Mozilla, MPL-2.0).
- Gumbo, stb_image and miniz will be vendored in later milestones. See
  `THIRD_PARTY.md`.

## License

TBD for the project as a whole; third-party licenses are listed in
`THIRD_PARTY.md`. NaviNet's original code is intended to be permissive.
