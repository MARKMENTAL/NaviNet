# NaviNet

A small, from-scratch web browser for the **Miyoo Mini Plus** running
**OnionOS 4.4**. It targets the retro web: HTML 3.2 pages with tables, images,
forms, and presentational markup. No JavaScript, no modern CSS engine, no SDL.

```
  640x480 fbdev ──► 180° dirty-rect blit
        ▲
   gamepad evdev ──► virtual pointer + on-screen keyboard
        ▲
   HTML/block tree ──► style ──► line layout ──► display list
        ▲
   HTTP/1.1 + mbedTLS (M2) ──► bundled CA roots
```

## Status

**M1: text engine, scrolling viewport, and browser chrome.** The app now boots
into a scrollable demo page with:

- bundled **Terminus** bitmap fonts in three sizes plus bold (8×16, 12×24,
  16×32), Latin-1 glyph coverage and UTF-8 decoding,
- block/inline layout: headings, paragraphs, bullet lists, preformatted
  panels, horizontal rules, alignment, bold/muted/link runs,
- word wrapping, over-long word breaking, mixed-size baseline alignment,
- a scrolling viewport with thin scrollbar, pointer with acceleration and
  edge auto-scroll, and a status bar,
- browser chrome: app badge, back/forward glyphs, URL field, key hints,
  pointer coordinates and scroll percentage.

**M0 (still available)** is the framebuffer/input diagnostic screen; run with
`--test-pattern`.

The roadmap and feature scope are in [`docs/PLAN.md`](docs/PLAN.md); device
quirks are in [`docs/DEVICE.md`](docs/DEVICE.md).

## Build

```sh
make fetch-toolchain   # GCC 8.3 / glibc 2.28 into .toolchain/ (pinned SHA-256)
make                   # cross-compiles build/arm/navinet
make test-host         # native tests: fonts, layout, browser, input, 180° blit
make package           # copies the binary into app/
```

Host-only preview (no device or framebuffer needed):

```sh
make host-smoke        # builds and renders build/host/screen.png
```

Fonts are committed as `src/text/fonts_data.c`. To regenerate from the pinned
Terminus 4.49.1 release:

```sh
make fonts             # downloads to .toolchain/fonts and rewrites fonts_data.c
```

## Install and run

The device is reachable over SSH (see `AGENTS.md`).

```sh
make deploy            # copies app/ to /mnt/SDCARD/App/NaviNet
make run               # runs via SSH with MainUI suspended; SELECT+MENU quits
make shot              # autoshot of the demo page → build/shot/shot.png
make dist              # dist/NaviNet.zip
```

On the device, use `./navinet --test-pattern` for the M0 diagnostic screen,
or `./navinet --scroll 850` to start part-way down the demo page. The same
options exist as environment variables (`NAVINET_TEST_PATTERN`,
`NAVINET_SCROLL`).

## Controls (M1 demo)

| Button | Action |
|---|---|
| D-pad | Move pointer (accelerates while held) |
| A | Click placeholder (link hit-testing is M3) |
| B | Back placeholder |
| L1 / R1 | Scroll up / down (hold repeats) |
| SELECT + L1 / R1 | Page up / down |
| SELECT + D-pad up/down | Scroll 32 px |
| MENU | Jump to top of page (Start page) |
| SELECT + MENU | Quit |
| Y / X | Address bar / keyboard placeholders (M2) |
| START | Reload placeholder |
| L2 / R2 | Text size placeholder (M2) |

Moving the pointer near the top or bottom of the viewport auto-scrolls.

## Layout and fonts

- `src/doc/`: block/run document model (`BLOCK_P`, `H1`–`H3`, `PRE`, `HR`,
  `LIST`, `CENTER`; `STYLE_BODY`, `BOLD`, `SMALL`, `MUTED`, `LINK`, `CODE`).
- `src/layout/`: line builder, whitespace collapsing, wrapping and hard-break,
  alignment, pre panels, link underlines; emits `OP_TEXT`, `OP_RECT`,
  `OP_HLINE` display ops.
- `src/text/`: UTF-8 decoder, font metrics, glyph lookup and drawing.
- `src/ui/browser.c`: chrome, scrollbar, pointer state, key mapping.
- `src/ui/demo.c`: temporary built-in page until HTML parsing lands.
- `src/ui/test_pattern.c`: M0 diagnostics.

The binary is ~220 KB and uses about 2.3 MB RSS on the device. Redraws are
skipped while the page is idle; continuous full-screen scrolling at 30 fps
uses roughly a quarter of one Cortex-A7 core. Dirty-rect presentation and
partial redraw are planned for the polish pass.

## Device notes

- The panel is mounted 180° rotated; the logical backbuffer is normal reading
  orientation and rotated when blitted.
- Buttons are raw evdev: A=space, B=leftctrl, X=leftshift, Y=leftalt,
  SELECT=rightctrl, START=enter, MENU=esc. Full map in `src/platform/input.h`.
- `keymon` continues to handle OnionOS hotkeys; NaviNet does not grab input.
- Apps live in `/mnt/SDCARD/App/<name>/` with `config.json` and `launch.sh`.
- The framebuffer's vertical offset (`vi.yoffset`) can be 0 or 480 depending on
  MainUI's last page; the blit honours the current offset.

## Third-party

- Toolchain: [shauninman/miyoomini-toolchain-buildroot](https://github.com/shauninman/miyoomini-toolchain-buildroot) v0.0.3 (GCC 8.3, glibc 2.28).
- Fonts: [Terminus](https://terminus-font.sourceforge.net/) 4.49.1 (SIL OFL
  1.1). The license ships in `app/licenses/`.
- Gumbo, mbedTLS, and image decoding will be vendored under `third_party/` as
  the engine comes online. See `THIRD_PARTY.md`.

## License

TBD for the project as a whole; third-party licenses are listed in
`THIRD_PARTY.md`. NaviNet's original code is intended to be permissive.
