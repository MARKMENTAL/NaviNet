# AGENTS.MD
This file is a guide to the codebase/workspace for AI Agents and humans as well. It is a light web rbwoser for the miyoo mini Plus Linux handheld, running the OnionOS 4.4.0 beta.

# Connecting to the miyoo mini plus via ssh

The Miyoo Mini Plus device can be accessed via this command below via sshpass.

account: root
pw: REDACTED_PASSWORD

`sshpass -p 'REDACTED_PASSWORD' ssh root@REDACTED_DEVICE_HOST`

# Directories of concern

Executable Breakdown by Directory

• /mnt/SDCARD/.tmp_update/bin/ — Holds the core system utilities, daemon binaries (like dropbear, keymon, audioserver), and the BusyBox binary/symlinks that make up the OnionOS runtime environment.
• /mnt/SDCARD/App/<AppName>/ — Stores standalone applications visible in the Apps menu (such as Package Manager or Tweaks), each usually containing its own launch.sh wrapper and specific binaries.
• /mnt/SDCARD/Emu/<SystemName>/ — Contains emulator launch scripts (launch.sh) and standalone emulator executables that aren't run through RetroArch.
• /mnt/SDCARD/RetroArch/ — Holds the main retroarch executable alongside .retroarch/cores/ for Libretro shared library cores.

# Project: NaviNet

A from-scratch C browser for HTML 3.2 pages. M2 (networking, TLS, on-screen
keyboard, HTML-to-text reader) is complete; see `docs/PLAN.md` for the full
architecture, feature scope and roadmap.

## Layout

```
src/main.c             app modes, navigation glue, loading/error flow
src/platform/          fbdev, evdev, logging
src/canvas/            clipping canvas, PPM screenshots, VGA canvas_text helper
src/text/              UTF-8, font metrics/draw, generated Terminus data
src/doc/               block/run document model (owns copied strings via doc_strdup_len)
src/layout/            line breaking, alignment, pre panels, draw ops
src/net/               url, charset, HTTP/1.1, mbedTLS TLS, fetch-to-document loader
src/html/              HTML entity decoder and M2 HTML-to-text block builder
src/ui/                browser chrome/state, OSK, demo page, pointer, test pattern
third_party/mbedtls/   vendored mbedTLS 3.6.2 (library/, include/, LICENSE)
app/                   OnionOS app (config.json, launch.sh, icon.png, res/cacert.pem, licenses/)
scripts/               toolchain, fonts, mbedTLS, deploy, run, screenshot, icon
docs/                  device notes and plan
```

## Build / deploy

```sh
make fetch-toolchain   # GCC 8.3 / glibc 2.28 into .toolchain/ (pinned SHA-256)
make                   # cross build: build/arm/navinet
make test-host         # native tests: fonts, layout, browser/OSK, URL, charset, HTML, input, 180° blit
make host-smoke        # host build + PPM/PNG screenshot, no device needed
make fonts             # regenerate src/text/fonts_data.c from Terminus 4.49.1
make fetch-mbedtls     # re-vendor third_party/mbedtls from pinned mbedTLS 3.6.2
make package           # copy binary into app/
make deploy            # scp app/ (binary, res/, licenses/) -> /mnt/SDCARD/App/NaviNet
make run               # run over SSH with MainUI stopped; SELECT+MENU quits
make shot              # autoshot on device + pull build/shot/shot.png
NAVINET_URL=https://example.com make shot   # live page autoshot
make dist              # dist/NaviNet.zip
```

Useful runtime flags/env: `--url URL` (`NAVINET_URL`), `--test-pattern`
(`NAVINET_TEST_PATTERN=1`) for the M0 diagnostic screen, `--scroll N`
(`NAVINET_SCROLL=N`), `--insecure` (`NAVINET_INSECURE=1`, debug only),
`NAVINET_SHOT`, `NAVINET_AUTOSHOT=1`, `NAVINET_CA_BUNDLE`,
`NAVINET_TIMEOUT_MS`, `NAVINET_SHOW_OSK`, `NAVINET_FB`, `NAVINET_INPUT`.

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
  `iconsel` work; 74x74 PNG) and `launch.sh`. OnionOS suspends MainUI while the
  app runs. When testing over SSH, do `killall -STOP MainUI` / `-CONT` around it.
- No CA certificate bundle is installed by OnionOS; NaviNet bundles its own.
- Screenshot helper: `make shot` runs `NAVINET_AUTOSHOT=1` and pulls the PPM;
  set `NAVINET_URL` in the environment to autoshot a live page.

## Conventions

- C11, warnings clean (`-Wall -Wextra ...`), no SDL, no JavaScript.
- Keep the framebuffer and browser engine separate; the host build must render
  to a plain file for tests.
- All app writes go under `app/data/` on the device (logs, screenshots,
  bookmarks later).
- Prefer bitmap fonts and 1-bit glyph blits; this device has no GPU.
- Fonts are `const struct font` objects; pass `&font_body`, `&font_small`, etc.
- Layout ops (`OP_TEXT`, `OP_RECT`, `OP_HLINE`) use page coordinates; the
  browser translates by `viewport_y - scroll_y` and clips to the viewport.
- Browser controls (M2): D-pad moves the pointer (accelerating), L1/R1 scroll
  while held, SELECT+L1/R1 page, SELECT+D-pad 32 px, Y/X opens the OSK/address
  bar, START reloads, MENU loads `navinet://start`, SELECT+MENU quits. While
  editing: D-pad selects keys on the QWERTY/symbol layers, A types, B backspace, Y space, START go,
  SELECT shift, L1/R1 caret, L2/R2 layer, X/MENU cancel. A/B link clicks and
  history remain placeholders until M3.
- Network fetch is synchronous with a 30 s per-hop deadline and a 2 MB body
  cap. `src/html/html_text.c` is the temporary M2 HTML-to-text converter; M3
  replaces it with Gumbo plus real block/inline layout.
- `mbedtls_config` is currently the mbedTLS 3.6.2 default (binary ~3.6 MB);
  trimming unused modules is an M5 task.

