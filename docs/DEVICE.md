# Device notes

Facts collected from the Miyoo Mini Plus running OnionOS 4.4.0 beta
(2026-01-20 build), and rechecked on the Red Onion fork v4.6.0-20261212.
Keep this file updated when new quirks are found.

## Access

SSH is provided by the OnionOS/Red Onion dropbear setup. Device host/user/password live
outside git in `env/miyoo-creds.md` (see `env/miyoo-creds.example.md`); the
deploy/run/shot scripts load it via `scripts/device-env.sh`, or set
`MIYOO_HOST` and `MIYOO_PASS` in the environment. The device gets its address
over Wi-Fi (`wlan0`), has working DNS, and `ntpd` exists. The clock was correct
at the time of testing (important for TLS certificate validation). On Red Onion
v4.6.0 an SSH login starts in `/` rather than `/mnt/SDCARD`; use absolute
paths or `cd /mnt/SDCARD` manually. The deploy/run/shot scripts already use
absolute `/mnt/SDCARD/App/NaviNet` paths and work unchanged.

## Hardware

- SigmaStar ARMv7 SoC, 2× Cortex-A7, NEON/VFPv4, hard-float.
- Kernel 4.9.84, glibc 2.28 (`ld-2.28.so`).
- 103,360 kB total RAM; roughly 70 MB available while idle.
- 640×480 display, 32bpp framebuffer, stride 2560, virtual height 960.
- Pixel layout: red offset 16, green 8, blue 0, alpha 24 (XRGB8888).

## Framebuffer

- `/dev/fb0` is world-writable in practice; the device runs as root.
- The panel is physically mounted **upside down**. Writing an image in normal
  reading order makes it appear rotated 180°. Rotate rows (and reverse each
  row) when blitting; keep the logical backbuffer unrotated.
- `fbset`: `geometry 640 480 640 960 32`, stride 2560 bytes.
- `fb0/rotate` is 0; do not expect hardware rotation.
- `vi.yoffset` is 0 or 480 depending on which of the two virtual pages MainUI
  left active. Read it at open and add it to the destination row in the blit;
  the sysfs `pan` file may still say `0,0`.
- Full-frame backbuffer is 1,228,800 bytes. Dirty rectangles avoid rewriting it
  every frame (M1 still redraws the full frame at 30 fps).

## Input

`/proc/bus/input/devices` exposes `soc:gpio_keys` as `/dev/input/event0`.
App reads must not use `EVIOCGRAB`; OnionOS `keymon` reads the same device for
global hotkeys. For automated tests `NAVINET_INPUT` can point at a FIFO, but
FAT on `/mnt/SDCARD` rejects `mkfifo` (`Operation not permitted`); create test
FIFOs under `/tmp` (tmpfs) and keep app data writes in `data/`.

| Physical | Linux keycode | evdev code |
|---|---|---|
| D-pad up | KEY_UP | 103 |
| D-pad down | KEY_DOWN | 108 |
| D-pad left | KEY_LEFT | 105 |
| D-pad right | KEY_RIGHT | 106 |
| A | KEY_SPACE | 57 |
| B | KEY_LEFTCTRL | 29 |
| X | KEY_LEFTSHIFT | 42 |
| Y | KEY_LEFTALT | 56 |
| L1 | KEY_E | 18 |
| R1 | KEY_T | 20 |
| L2 | KEY_TAB | 15 |
| R2 | KEY_BACKSPACE | 14 |
| SELECT | KEY_RIGHTCTRL | 97 |
| START | KEY_ENTER | 28 |
| MENU | KEY_ESC | 1 |
| POWER | KEY_POWER | 116 |

## App lifecycle

- Apps live in `/mnt/SDCARD/App/<Name>/` with `config.json` (`label`, `icon`,
  `iconsel`, `launch`, `description`) and `launch.sh`.
- `config.json` accepts paths relative to the app directory for `icon` and
  `iconsel`; 74×74 PNGs match the current theme's app icons.
- OnionOS stops MainUI while an app runs and resumes it when `launch.sh`
  exits. When testing over SSH, do it manually:
  `killall -STOP MainUI`, run the app, then `killall -CONT MainUI`.
- Red Onion v4.6.0 keeps the `MainUI` process name (binary under
  `.tmp_update/mainui-test/MainUI`) and the same STOP/CONT lifecycle;
  `launch.sh` logs the installed `onionVersion` file (`v4.6.0-20261212`).
- `launch.sh` should always exit 0; OnionOS treats status ≥ 128 as a fatal
  error.
- Write logs/data inside the app folder (`./data`), not to `/tmp`, so they
  survive sleeps and are easy to fetch.

## Toolchain

OnionOS/MinUI's GCC 8.3 / glibc 2.28 toolchain:

```
https://github.com/shauninman/miyoomini-toolchain-buildroot/releases/download/v0.0.3/miyoomini-toolchain.tar.xz
```

Target flags used by NaviNet:

```
-march=armv7-a -mtune=cortex-a7 -mfpu=neon-vfpv4 -mfloat-abi=hard
```

The binary must not require glibc newer than 2.28. Vendored dependencies are
statically linked; only libc/libm/libpthread should be dynamic.

## Network / TLS

- The device has **no CA certificate bundle** installed; `curl` fails with a
  cert-path error unless `-k` is used. NaviNet ships its own root store at
  `app/res/cacert.pem` (Mozilla bundle, 113 roots) and finds it via
  `NAVINET_CA_BUNDLE`, `res/cacert.pem`, or `app/res/cacert.pem`.
- mbedTLS 3.6.2 negotiates TLS 1.3 with example.com and Hacker News on the
  device. Plain HTTP and redirects (`http://github.com` → `https://github.com`)
  work as well.
- `example.com`, `info.cern.ch`, Hacker News, `lite.duckduckgo.com`,
  `wiby.me`, `68k.news` (redirects to FrogFind news), mobile Wikipedia and
  FrogFind were all reachable with the final v0.1.0 TLS/HTTP stack.
- Mobile Wikipedia loads; its SVG logo asset is unsupported (fallback text is
  rendered), matching the documented image format limits.
- CA parsing and network setup are lazy: the start page opens offline and
  TLS is initialised on the first URL fetch.
- Gzip-encoded responses are not decoded yet; the client sends
  `Accept-Encoding: identity`.

## Performance notes

- M3 device test: example.com / info.cern.ch fetch in about 1 second including
  startup; Hacker News loads (originally via Gumbo, now ADP1) and uses ~4.1 MB
  RSS while idle.
- M4b device test: the local image fixture page rendered on device with
  floated/inline images, border, linked image and alt fallback.
- M4c device test: the local table fixture page rendered on device with
  border grid, caption, colspan/rowspan, cell background colours and nested
  tables.
- M4d device test: the local form fixture page rendered on device with text,
  masked password, disabled field, checkbox/radio, select, textarea and
  button controls.
- M4e device test: the generated start page rendered on device with seeded
  bookmark links and the FrogFind search form; a live
  `http://frogfind.com/?q=retro+browser` search fetched and rendered results.
- M5a device test: the start page and `https://example.com/` render correctly
  with damage-tracked partial redraws and scroll-shifting backbuffer updates;
  host `test_render` verifies incremental output matches a full redraw
  pixel-for-pixel through pointer, scroll, hover, OSK and form interactions.
- M5b device test: a 300-row / 48 KB nested/spanned table fixture rendered on
  device with ~6.0 MB `VmHWM` after load; host stress test covers layout
  correctness through the measure-only height pass.
- M5c device test: trimmed mbedTLS config negotiates TLS 1.3 with example.com
  and Hacker News, TLS 1.2 with a local OpenSSL test server (`--insecure`),
  and HTTP with FrogFind; bundled CA bundle parses and verifies normally. The
  packaged stripped `app/navinet` is ~723 KB while
  `build/arm/navinet` stays ~3.7 MB unstripped for debugging; ARM text dropped
  from ~983 KB to ~736 KB.
- M5d device test: the generated start page rendered on device in Compact,
  Normal and Large text sizes by seeding `settings.txt`; host tests cover
  L2/R2 cycling/clamping, settings persistence preserving both keys, and
  fit-to-width bounds for images/tables/form controls in all presets.
- M5e device soak (v0.1.0): the release binary ran a 12-URL matrix twice
  (24 loads, all exit status 0): example.com, news.ycombinator.com,
  info.cern.ch, lite.duckduckgo.com, wiby.me, 68k.news, mobile Wikipedia,
  FrogFind search, local images/tables/forms fixtures and the 48 KB
  large-table fixture. Expected fallback paths behaved: missing fixture PNG
  returned 404 alt fallback, SVG logo asset unsupported fallback. Interactive
  idle checks after load: example.com 0 CPU ticks over 5 s and
  ~3.3 MB `VmHWM`; Hacker News ~4.2 MB `VmHWM`, 2 CPU ticks over 5 s, stable
  RSS. Release zip: ~486 KB, containing `LICENSE`, `README.md`,
  `THIRD_PARTY.md`, `licenses/`, `res/`, `config.json`, `launch.sh`, `icon.png`,
  stripped `navinet` and empty `data/`; launch.sh/navinet are 755 in the zip.
- M6 device test: expanded font/theme build verified on device for the start
  page (Dracula theme + ProggyClean CE Nerd Font showing selected font control),
  and `tests/fixtures/utf8_nerd.html` rendered with ProggyClean CE (Nerd icons),
  Terminus + Nord (Powerline native to Terminus, non-Terminus icons fall back to
  `?`) and DepartureMono + Gruvbox Light — all exit 0. Bundled fonts include
  Terminus all-BMP plus BMP-only Nerd Fonts (supplementary Material Design
  fonts omitted); theme changes recolor header/footer/page/controls/OSK.
- M6.1 device test: row-packing fix verified on device with ProggyClean CE on
  `tests/fixtures/utf8_nerd.html` and the reported `https://mentalnet.xyz/hobby.php`
  page; repeated `e` artifacts in Projects/Retro/Console/Forgejo are gone,
  Nerd icons and UTF-8 text render cleanly. Host generator now self-checks
  packed rows against Pillow masks for every glyph.
- KF1 device test: US-style OSK rendered on device (number row top, QWERTY
  rows, bottom shortcuts, shifted symbols) and host `test_browser`/render/
  form suites pass.
- QSI1 device sanity: ARM build/package deployed; host `test_browser` verifies
  double-tap L1 top / R1 bottom, long-hold and tap-gap rejection, SELECT+L1/R1
  paging isolation. OSK caret tests still pass.
- FI1 device test: ARM build/package deployed; an on-device temporary harness
  rendered the find box above the OSK in edit mode and the results view with
  orange current / amber other match highlights, black matched text and the
  bottom-right find count box; `app/navinet` autoshot sanity exited 0. Host
  `test_find` covers OSK typing/search/cycle/wrap/no-match/B-close/clear and
  `test_render` covers incremental damage equivalence through find editing,
  results, cycling and closing.
- DMFI1 device test: checked DMFM is enabled in the shipped ARM package
  (`app/navinet` ~3.95 MB stripped, ~12 KB larger than FI1). On device, normal
  and `NAVINET_DMFM_GUARD=1` autoshots produced byte-identical PPMs for both the
  start page and `https://example.com/`; timings were ~0.17 s vs ~0.19 s
  (start) and ~0.73 s vs ~0.76 s (example.com), with live=0 blocks at exit.
  Tracked peak was ~315 blocks / 1.30 MB on the start page and ~1.68 MB on
  example.com; quarantine peaked at 32 blocks under the default 128 KB cap.
  Host `test-host` passes all 19 suites, including guard-mode runs of browser/
  render/find/table/form, and `test_dmfm` exercises fatal double/foreign/
  interior free, overflow/underflow, UAF, canary corruption, quarantine
  eviction/poisoning, arena reset/stats, and guard-page SIGSEGV/SIGABRT paths.
- CRS1 device test: ARM package deployed (~3.99 MB stripped). Device autoshots
  verified the CRustScript playground console/default sample, the `sample=dom`
  DOM update (console showed old/new text, target updated to “Updated by
  CRustScript!”, 31 steps), and a local HTTP fixture with inline
  `<SCRIPT TYPE="text/crustscript">` updating a heading/paragraph plus
  `document.write` output. Host `test_crs` passes in normal and
  `NAVINET_DMFM_GUARD=1` modes; all 20 suites pass.
- CRS2 device test: ARM package deployed (~4.01 MB stripped). A local HTTP
  fixture loaded an external `main.crs` via `<SCRIPT TYPE="text/crustscript"
  SRC="main.crs">` and ran it on-device (heading/paragraph updated, document
  output rendered, closure callback registered). A device harness ran the
  playground click-event sample, simulated A activation over the DOM target,
  and verified the persistent callback updated target text to “Clicked by
  CRustScript event!”, console output included “click event fired!”, and status
  read “Event click - 9 steps”. Host `test_crs2` and all 21 suites pass
  (including `NAVINET_DMFM_GUARD=1`).
- CRS3 device test: ARM package deployed (~4.05 MB stripped). A local HTTP
  fixture ran Vec literals with `filter`/`map`/`collect` and iterator `sum`, a
  Map with insert/update/get, `Result`/tuple `match` and DOM `set_text`; the
  device autoshot showed “CRS3 Device OK” with
  `evens=3 sum=120 ada=12 zed=missing ok=42`. A cross-compiled `test_crs3`
  binary also passed on-device (all language/diagnostics checks, persistent
  event callbacks capturing Vec/Map/Option state, shared captures across two
  handlers, and playground samples). Host `test_crs3` and all 22 suites pass
  (including `NAVINET_DMFM_GUARD=1`).
- PRF1 device test: ARM package deployed (~4.05 MB stripped). Cross-compiled
  `test_http` and `test_form` binaries passed on-device (loopback POST wire
  format, 301/302/303→GET and 307/308 POST redirects, loader POST HTML, form
  pending-request encoding/edge cases). A local HTTP fixture served a POST form;
  the device harness clicked Submit and produced pending
  `POST http://<dev-host>:8765/echo?src=dev` with body
  `q=hello+from+device&go=Send` (27 bytes). The server logged
  `POST /echo?src=dev ctype=application/x-www-form-urlencoded len=27` and the
  rendered response screenshot showed “POST OK” plus the echoed method, path,
  content type and body. The deployed app also loaded the fixture form over
  HTTP with `make shot`. Host `test_http`/`test_form` and all 23 suites pass
  (including `NAVINET_DMFM_GUARD=1`).
- JDFC1 device test: ARM package deployed (~4.05 MB stripped). Cross-compiled
  `test_form` passed on-device including the new onload compatibility cases. A
  local `/app/loading.php` fixture matched the PHP loading page (hidden POST
  form, `body onload="document.forms[0].submit();"`, `<noscript>` fallback);
  the device harness loaded it, auto-queued
  `POST http://<dev-host>:8765/app/generate.php` with body
  `prompt=a+%26+b&size=512` (23 bytes), received the POST echo response and
  rendered a screenshot showing “Image Generated”, `method=POST`,
  `type=application/x-www-form-urlencoded` and the echoed body. Server log
  confirmed `POST /app/generate.php` after `GET /app/loading.php`. Host
  `test_form` passes normal and `NAVINET_DMFM_GUARD=1`; all 23 suites pass.
- BCI1 device test: ARM package deployed (~4.06 MB stripped). Cross-compiled
  `test_http` and `test_form` passed on-device, including loopback cookie
  redirect/path/Secure/deletion/bounds tests. A live probe against
  `http://<lan-test-host>:9000` ran the complete PHP flow on-device:
  POST `loading.php` (1007 bytes) -> JDFC1 auto-request POST `generate.php`
  -> `302 result.php` with `Set-Cookie: PHPSESSID=...` retained by the cookie
  jar -> `result.php` returned “Stable Diffusion Result” HTML (1293 bytes) and
  its `generated_*.jpg` (64x64) fetched/decoded successfully (`loaded=1
  failed=0`). The same live probe passed on host; all 23 host suites pass
  normal and `NAVINET_DMFM_GUARD=1`.
- NNTT1 device test: complex LORA prompt
  `[ZhengILLUS:0.75] a highly detailed cyberpunk city at night, neon
  reflections, cinematic lighting` at 768x768, 35 steps took ~29.9 s on the PHP
  target (measured at the edge of the old 30 s timeout). With the new 180 s
  default, host and Miyoo Mini Plus probes completed the full flow:
  POST `loading.php` -> JDFC1 POST `generate.php` -> `302 result.php` with cookie
  -> “Stable Diffusion Result” (1629 bytes) and `generated_*.jpg` (67424 bytes,
  768x768) decoded (`loaded=1 failed=0`). Cross-compiled `test_http`/`test_form`
  passed on-device, including delayed-response timeout tests; host all 23
  suites pass normal and `NAVINET_DMFM_GUARD=1`; deployed package ~4.06 MB
  stripped.
- DLI1 device test: ARM package deployed (~4.07 MB stripped). Cross-compiled
  `test_http` (including chunked/large 2.5 MiB stream/collision/filename tests),
  `test_browser` (SELECT+Y page/image/internal-page cases) and `test_form`
  passed on-device. A live target harness ran POST `loading.php` -> JDFC1
  `generate.php` -> `result.php`, then auto-downloaded the result image URL to
  the default `/mnt/SDCARD/NaviNetDownloads/generated_*.jpg` (streamed, 1548
  bytes) and force-downloaded the result HTML via `download_url_request` to
  `/mnt/SDCARD/NaviNetDownloads/result.php` (streamed, 23 bytes); both files
  verified and cleaned up. Host all 23 suites pass normal and
  `NAVINET_DMFM_GUARD=1`.
- JPBV1 device test: ARM package deployed (~4.07 MB stripped). A live target
  harness generated a `512x512` image (`[ZhengILLUS:0.75] test`, 4 steps),
  loaded its direct URL into the JPBV1 viewer (`viewer image: 512x512`), fit
  initially at `83%`, zoomed to `100%` with R2, and produced a device
  screenshot showing the centered fit image with `512x512 Fit 83%` status and
  viewer controls. `SELECT + Y` from the viewer streamed/downloaded the image
  to `/mnt/SDCARD/NaviNetDownloads/generated_*.jpg` (3292 bytes) and the file
  was verified then cleaned up. Cross-compiled `test_http`, `test_browser`,
  `test_form`, and `test_image_view` (with fixtures copied) passed on-device;
  host all 24 suites pass normal and `NAVINET_DMFM_GUARD=1`.
- ODP1 device test: ARM package deployed (~4.08 MB stripped).
  Cross-compiled `test_offline_pages` passed on-device with a generated
  filesystem fixture tree. With fixtures copied to `/mnt/SDCARD/NaviNetPages`,
  device autoshots verified: `navinet://pages/index.html` (heading, local BMP
  image, external `scripts/app.crs` updating text to “Offline CRustScript OK”),
  `navinet://pages/listing/` (generated “Index of /listing/” with parent link,
  `b file.txt`, `hello.txt`), and direct `navinet://pages/img/pic.bmp` opening
  JPBV1 viewer with `2x2 100%` status. Host all 25 suites pass normal and
  `NAVINET_DMFM_GUARD=1`.
- CRS4 device test: ARM package deployed (~4.09 MB stripped). Cross-compiled
  `test_crs4` passed on-device (diagnostics, scheduler/caps/errors, DOM and
  playground timer coverage). A device screenshot harness loaded a page with a
  300 ms timeout, a 300 ms interval and a 950 ms clearing timeout, advanced the
  browser clock through 1.0 s, and produced a device screenshot showing
  “CRustScript Timers”, “Timeout fired on device!” and “ticks=3”. Host all 26
  suites pass normal, and `test_crs4` passes with `NAVINET_DMFM_GUARD=1`.
- GT text race demo device test: `tests/fixtures/gt_text_race.html` copied to
  `/mnt/SDCARD/NaviNetPages/gt_text_race.html`. A cross-compiled device harness
  loaded it via the offline page loader and advanced browser ticks through the
  full race; screenshots verified the mid-race live board (“GREEN FLAG - LAP
  3/5”, “RACE CLOCK 0:17.0”, RX-7 Spirit leading, lights/lead/fastest-lap log)
  and final classification (“CHECKERED FLAG - RACE COMPLETE”, “RACE CLOCK
  0:57.8”, Supra RZ P1 through Impreza 22B P5, fastest lap RX-7 Spirit 0:08.5).
  Host harness under normal and `NAVINET_DMFM_GUARD=1` reported clean timers
  (0 active after stop timeout), zero scratch live bytes and ~2.7 KB page peak.
- CRS5 device test: ARM package deployed (~4.09 MB stripped). Cross-compiled
  `test_crs5` passed on-device, including diagnostics, range/float/probability
  checks, RNG timer persistence, playground random sample, and two runs of the
  randomized `gt_text_race.html` + external `gt_text_race.crs` fixture
  producing different final standings and logs. Both files were copied to
  `/mnt/SDCARD/NaviNetPages/`; host all 27 suites pass normal, and `test_crs5`
  passes with `NAVINET_DMFM_GUARD=1`.
- M6 shipped binary is ~3.9 MB stripped / ~6.8 MB unstripped (M6 approved 3–4 MB
  binary budget for font data); release zip ~1.6 MB (under 2 MB). Static
  mbedTLS 3.6.2 (NaviNet client config), libjpeg-turbo 3.2.2 (C-only
  decoder), spng 0.7.4, zlib 1.4, `--gc-sections`; HTML parsing is first-party
  since ADP1. Project license: GPLv3 (`LICENSE` and
  `licenses/NaviNet-GPL-3.0.txt`); Nerd font licenses/notice also in
  `licenses/`.
- SDI1 image decoding verification: the 28-suite host run passes both in
  normal mode and with `NAVINET_DMFM_GUARD=1` (the dedicated `test_dmfm` suite
  toggles guard mode itself). `test_stream_image` exercises baseline and
  1200×900 4:4:4 progressive JPEG, an oversized 2000×1500 4:4:4 progressive
  JPEG rejected before coefficient allocation under the 10 MiB bound, >1.5 MP
  PNG, Adam7/palette+tRNS/16-bit PNG, interlaced/transparent/256-color GIFs,
  BMP 1/4/8/16/24/32-bit/core/bitfield/top-down/alpha variants, truncated
  streams and guarded DMFM cleanup; it asserts bounded live DMFM bytes while
  huge PNG and progressive JPEG decodes are held (no full-resolution RGBA
  temporary). Inline loader paths are verified to produce 640×480-bounded
  buffers from a 1600×1200 offline asset while keeping natural dimensions for
  layout/viewer coordinates.
- SDI1 device verification: ARM cross-build succeeds (`build/arm/navinet`
  ~9.3 MB unstripped, `app/navinet` ~4.2 MB stripped, release zip ~1.9 MB)
  and deployed to the Miyoo; `make shot` autoshot exited 0. Local offline
  fixtures under `navinet://pages/sdi1/` verified, all exiting 0 with DMFM
  `live=0` at exit:
  - start page: 0.19 s wall, `VmHWM` 3564 KB, DMFM peak 613 blocks / 1.30 MB.
  - inline 1600×1200 PNG decoded to 640×480: 0.39 s wall, `VmHWM` ~5040 KB,
    DMFM peak 2.63 MB.
  - inline 1200×900 progressive JPEG decoded to 600×450: 0.41 s wall,
    `VmHWM` 11092 KB, DMFM peak 8.98 MB (coefficient buffer dominates).
  - direct 1600×1200 PNG viewer downsampled under the 1.5 MP cap: 0.61 s
    wall, `VmHWM` 9460 KB, DMFM peak 7.40 MB.
  - direct 1200×900 progressive JPEG viewer: 0.59 s wall, `VmHWM` 14140 KB,
    DMFM peak 12.25 MB.
  - direct 2000×1500 4:4:4 progressive JPEG rejection path: 0.17 s wall,
    `VmHWM` ~3724 KB, DMFM peak 1.41 MB, clean error page and autoshot exit 0.

- ADP1 HTML arena verification: the 29-suite host run passes both in normal
  mode and with `NAVINET_DMFM_GUARD=1` (the dedicated `test_dmfm` suite
  toggles guard mode itself). `test_html_arena` verifies a 1200-paragraph page
  uses ~1.49 MB of document arena and <64 live DMFM blocks instead of
  thousands of per-node blocks, start-page document arena ~127 KB, entity/
  title/base/body attrs, implicit p/li/table/option/select/button/textarea
  recovery, DOM/form/image/script metadata, depth/attribute/node/script/image/
  8 MB arena caps, and 400 deterministic malformed fuzz documents; cleanup
  returns DMFM live blocks/bytes to their baseline. ARM cross-build succeeds
  (`build/arm/navinet` ~8.4 MB unstripped, `app/navinet` ~3.9 MB stripped,
  release zip ~1.8 MB, Gumbo removed). Deployed to the Miyoo and verified
  local `navinet://pages/adp1/` fixtures, all autoshot exit 0 with DMFM
  `live=0` at exit:
  - start page: 0.19 s wall, `VmHWM` 3704 KB, DMFM peak 37 blocks / 1.41 MB.
  - tables fixture: 0.18 s wall, `VmHWM` 3672 KB, DMFM peak 36 blocks / 1.40 MB.
  - forms fixture: 0.18 s wall, `VmHWM` 3800 KB, DMFM peak 36 blocks / 1.40 MB.
  - UTF-8/Nerd fixture: 0.17 s wall, `VmHWM` 3672 KB, DMFM peak 36 / 1.39 MB.
  - 110 KB / 1200-paragraph page: 0.42 s wall, `VmHWM` 6072 KB, DMFM peak
    36 blocks / 4.67 MB (layout working set dominates; 7289 short alloc/free
    calls, live returns to zero).
- LDR1 cooperative loading verification: all 30 host suites pass in normal
  mode and with `NAVINET_DMFM_GUARD=1` (the dedicated `test_dmfm` suite toggles
  guard mode itself). `test_async_load` covers stackless continuation/wait
  propagation with no DMFM allocation, incremental HTTP (delayed headers/body),
  staged page → images → external script order, sync wrappers over the same
  jobs, manual download success, cancellation during page assets and `.part`
  download streaming (zero DMFM live blocks/bytes vs baseline, temp files
  removed, empty download dir), and browser activity stop/Back behavior.
  Host `make host-smoke` passes; host autoshot of a delayed local HTTP page with
  an image and external `.crs` succeeded (`live=0`); live host HTTPS
  `https://example.com/` negotiated TLS 1.3 and exited 0 (`live=0`). A host
  FIFO-input slow-page harness (server delays 5 s) processed SELECT+START stop
  at ~0.3 s and SELECT+MENU quit ~0.42 s later, proving input/render continued
  while the fetch was pending. ARM build/package/dist succeeded with stripped
  package ~3.9 MB and release zip ~1.8 MB, no new warnings.
- LDR1 device verification: ARM package deployed to the Miyoo. Local async page
  `http://192.168.86.26:8765/async.html` (HTML + BMP image + external `.crs`,
  150 ms delays) autoshot exited 0 in 0.77 s wall with `VmHWM` 4164 KB, DMFM
  peak 36 blocks / 1.75 MB, `live=0`, confirming image and script fetched after
  HTML. Interaction test used a 5 s delayed local page, `NAVINET_INPUT` pointed
  at a FIFO in `/tmp` tmpfs (FAT `/mnt/SDCARD` rejects `mkfifo` with EPERM), and
  a cross-compiled ARM writer sent SELECT+START at ~0.35 s then SELECT+MENU;
  NaviNet exited 0 in 0.86 s total (before the 5 s response) with `VmHWM`
  4212 KB, DMFM peak 36 blocks / 1.75 MB, `live=0`, proving stop/cancel and
  quit were handled while the load was pending. Real-network autoshot test:
  `https://news.ycombinator.com/item?id=50971112` (232 KB HTML, 159 comment
  heads) loaded and rendered cleanly; two runs took ~14.1 s and 9.93 s due to
  the existing 20 sequential TLS image fetches (nine `s.gif` plus icons),
  with `VmHWM` 7204 KB, DMFM peak 222 blocks / 4.86 MB, `live=0`, and clean
  screenshots. This confirms cooperative loading avoids the 5–14 s UI freeze;
  the final body still commits after assets finish (no progressive reveal),
  and parsing/decode/layout plus libc DNS remain synchronous bounded phases.
- Release 0.2.0 verification (Red Onion v4.6.0-20261212): `Makefile` version
  bumped to 0.2.0, host and ARM builds report `NaviNet 0.2.0`, and all 30 host
  suites pass normal and with `NAVINET_DMFM_GUARD=1`; `make host-smoke` passes.
  `make dist` produced `dist/NaviNet-0.2.0.zip` (1,814,426 bytes), stripped
  `app/navinet` (4,065,128 bytes), `dist/NaviNet-v0.2.0.md` and
  `dist/NaviNet-v0.2.0-SHA256SUMS.txt`; zip integrity and `sha256sum -c`
  verified. On the Red Onion device (SSH login cwd `/`), `make deploy` and
  `make shot` worked unchanged (absolute paths), the screenshot autoshot
  exited 0, and `./navinet --version` printed `NaviNet 0.2.0`. Running
  `launch.sh` with `NAVINET_AUTOSHOT=1` exited 0 and appended a new log block
  showing `onion: v4.6.0-20261212`, `NaviNet 0.2.0` and clean shutdown;
  `MainUI` was resumed to sleeping state after `killall -CONT MainUI`. A local
  async page (HTML + BMP image + external `.crs`, 150 ms delays) autoshot
  exited 0 in 0.75 s wall with `VmHWM` 4164 KB, DMFM peak 36 blocks / 1.75 MB
  and `live=0`.
- Release 0.2.1 verification: `Makefile` version bumped to 0.2.1; host, ARM
  and desktop builds report `NaviNet 0.2.1`, all 31 host suites pass normal and
  with `NAVINET_DMFM_GUARD=1`, and `make host-smoke`/`make desktop-smoke` pass.
  `make dist` produced `dist/NaviNet-0.2.1.zip` (1,816,161 bytes), stripped
  `app/navinet` (4,077,416 bytes), `dist/NaviNet-v0.2.1.md` and
  `dist/NaviNet-v0.2.1-SHA256SUMS.txt`; zip integrity and `sha256sum -c`
  verified. `make deploy` deployed the updated app to the Red Onion device and
  `/mnt/SDCARD/App/NaviNet/navinet --version` printed `NaviNet 0.2.1`.
- Release 0.2.2 verification: `Makefile` version bumped to 0.2.2 and README
  release artifact names updated; host, ARM and desktop builds report
  `NaviNet 0.2.2`, all 31 host suites pass normal and with
  `NAVINET_DMFM_GUARD=1`, and `make host-smoke`/`make desktop-smoke` pass.
  `make dist` produced `dist/NaviNet-0.2.2.zip` (1,822,863 bytes, SHA-256
  `2bd1710260354760c97fd7291d25f7a733c98021bb6529f16959a438ab721d50`),
  stripped `app/navinet` (4,089,704 bytes), `dist/NaviNet-v0.2.2.md` and
  `dist/NaviNet-v0.2.2-SHA256SUMS.txt`; zip integrity and `sha256sum -c`
  verified. `make deploy` deployed the updated app to the Red Onion device and
  `/mnt/SDCARD/App/NaviNet/navinet --version` printed `NaviNet 0.2.2`.
- DESKTOP1 device regression: after extracting the shared session/navigation
  code and adding desktop browser APIs, the ARM package was rebuilt/deployed on
  Red Onion v4.6.0; the local HTTP test page (HTML + image + external `.crs`)
  autoshot exited 0, rendered the page, and reported DMFM `live=0` (peak 36
  blocks / 1.75 MB). Desktop itself was verified on the Linux Xorg display with
  Motif 2.3.8; follow-up desktop checks fixed CA bundle packaging for launches
  outside the repo root, verified HTTPS BMP/JPEG/PNG/GIF images plus direct
  viewer with a local TLS fixture, and verified Ctrl+C/V page selection and
  text-field clipboard exchange with an external X11 client; see
  `docs/DESKTOP.md`; follow-up desktop UI work replaced the drawn N with the
  shared Sunset Brass logo and made Motif chrome follow browser themes
  (default/Dracula/Gruvbox Light plus runtime theme switching verified).
- MSCI1 verification: clean host/ARM/desktop/package builds with no warnings;
  all 31 host suites pass normal and with `NAVINET_DMFM_GUARD=1`;
  `make desktop-smoke` reports `NaviNet 0.2.0` and `make host-smoke` passes.
  `test_form` covers block-cursor focus, D-pad movement, hold-A timing,
  selection copy/paste, empty clipboard, selection replacement, cross-field
  paste, textarea selection + OSK replacement, commit/cancel and DMFM cleanup;
  `test_render` covers incremental damage equivalence for block-cursor,
  selection-mode and OSK rendering. ARM package deployed to the Red Onion
  device and `make shot` autoshot exited 0 (screenshot written, clean stop);
  the interactive Miyoo hold-A selection flow is host-tested but not manually
  exercised on-device.
- MSCI2 verification: clean host/ARM/desktop/package builds with no warnings;
  all 31 host suites pass normal and with `NAVINET_DMFM_GUARD=1`;
  `make desktop-smoke` and `make host-smoke` pass. `INLINE_EDIT_HOLD_SELECT_SEC`
  in `src/ui/browser.c` drives the hold-A selection threshold, and `test_form`
  covers block-cursor START newline insertion, line-cache splitting, D-pad
  movement across new lines, rendered textarea rows, `%0A` form encoding,
  selection-mode START no-op and single-line START no-op behavior.
- KF2 verification: clean host/ARM/desktop/package builds with no warnings;
  all 31 host suites pass normal and with `NAVINET_DMFM_GUARD=1`;
  `make desktop-smoke` and `make host-smoke` pass. `test_browser`, `test_form`,
  `test_find` and `test_render` cover the 11-key top row with DEL, row-aware
  navigation/damage, B done/go/find, START textarea newline while typing, and
  the hidden form-field top-bar edit view (render test compares top-bar pixels
  against the normal URL view).
- MSCI3 verification: clean host/ARM/desktop/package builds with no warnings;
  all 31 host suites pass normal and with `NAVINET_DMFM_GUARD=1`;
  `make desktop-smoke` and `make host-smoke` pass. `test_form` covers R1 paste
  in block-cursor mode at the cursor after START-inserted newlines, multi-line
  clipboard paste/line-cache positions, empty-clipboard status and single-line
  newline-to-space paste behavior.
- MSCI4 verification: clean host/ARM/desktop/package builds with no warnings;
  all 31 host suites pass normal and with `NAVINET_DMFM_GUARD=1`;
  `make desktop-smoke` and `make host-smoke` pass. `test_form` covers OSK
  viewport shrink/restore, field scroll-into-view above the keyboard,
  tall-textarea caret visibility, X deletion of highlighted textarea/single-line
  selections, no-selection X cancel and MENU cancel; `test_render` covers
  viewport transitions and incremental redraw equivalence for address/find/form
  OSK editing.
- AGIF1 verification: clean host/ARM/desktop/package builds with no warnings;
  all 31 host suites pass normal and with `NAVINET_DMFM_GUARD=1`;
  `make desktop-smoke` and `make host-smoke` pass. `test_stream_image` covers
  animated GIF frame/delay/loop decoding, disposal 1/2/3, transparency, local
  palettes, interlacing, frame/byte caps, truncated cleanup, offline loader
  frames, inline/desktop/viewer animation ticks and incremental render
  equivalence.
- DIB1 verification: clean host/ARM/desktop/package builds with no warnings;
  all 31 host suites pass normal and with `NAVINET_DMFM_GUARD=1`;
  `make desktop-smoke` and `make host-smoke` pass. `test_stream_image` covers
  100 distinct offline images loading with no fetch-count cap, the 16 MB raw
  image download budget stopping later images, and the 8 MB decoded budget
  stopping later images; `test_async_load` covers a cooperative HTTP page with
  25 images. The badge-gallery page's 29 image entries total about 1.8 MB
  decoded, so the previous missing bottom images were caused by the 20-fetch
  cap rather than memory exhaustion.
- TERM1 verification: clean host/ARM/desktop/package builds with no warnings;
  all 31 host suites pass normal and with `NAVINET_DMFM_GUARD=1`;
  `make desktop-smoke` and `make host-smoke` pass. Live desktop check of
  `https://mentalnet.xyz/badge-gallery.html` rendered the `div.terminal` badge
  wall as a Motif-style window with title `void@abyss:~/badge-vault — ls -la`
  and all 29 image entries loaded (including the animated badge GIFs).
  `make deploy` pushed the updated build to the Red Onion device.
- TERM2 verification: clean host/ARM/desktop/package builds with no warnings;
  all 31 host suites pass normal and with `NAVINET_DMFM_GUARD=1`;
  `make desktop-smoke` and `make host-smoke` pass. Live desktop check of
  `https://mentalnet.xyz/badge-gallery.html` confirmed square clipped window
  controls with centered minimize/maximize/close glyphs and all 29 images
  loaded; `test_render` verifies default Terminus fallback, Nerd font maximize
  glyph, no icon pixels outside button squares and theme chrome colors.
- TERM3 verification: clean host/ARM/desktop/package builds with no warnings;
  all 31 host suites pass normal and with `NAVINET_DMFM_GUARD=1`;
  `make desktop-smoke` and `make host-smoke` pass. Live desktop check of
  `https://mentalnet.xyz/badge-gallery.html` confirmed the mwm-style frame,
  left Options button, centered title rail, right Minimize/Maximize controls
  and all 29 images loaded. `make deploy` pushed the updated build to the
  Miyoo Mini Plus.
- TERM4 verification: clean host/ARM/desktop/package builds with no warnings;
  all 31 host suites pass normal and with `NAVINET_DMFM_GUARD=1`;
  `make desktop-smoke` and `make host-smoke` pass. Live desktop check of
  `https://mentalnet.xyz/badge-gallery.html` confirmed pure-geometry nested
  bevel controls (tiny centered Minimize square/dot and larger Maximize square
  with clean matte collars) and all 29 images loaded. `make deploy` pushed the
  updated build to the Miyoo Mini Plus.
- TERM5 verification: clean host/ARM/desktop/package builds with no warnings;
  all 31 host suites pass normal and with `NAVINET_DMFM_GUARD=1`;
  `make desktop-smoke` and `make host-smoke` pass. Live desktop check of
  `https://mentalnet.xyz/badge-gallery.html` confirmed the single centered
  Motif Window Menu horizontal bar on the left title-bar control and all 29
  images loaded. `make deploy` pushed the updated build to the Miyoo Mini Plus.
- CRS6 verification: clean host/ARM/desktop/package builds with no warnings;
  all 31 host suites pass normal and with `NAVINET_DMFM_GUARD=1`;
  `make desktop-smoke` and `make host-smoke` pass. Desktop verification of
  `navinet://playground?sample=windows&run=1` confirmed the Custom HTML Windows
  section (HTML snippet, updated live Motif window and CRustScript-created
  terminal window). `make deploy` pushed the updated build to the Miyoo Mini
  Plus.
- CRS7 verification: clean host/ARM/desktop/package builds with no warnings;
  all 31 host suites pass normal and with `NAVINET_DMFM_GUARD=1`;
  `make desktop-smoke` and `make host-smoke` pass. Desktop verification opened
  `navinet://playground?sample=windows&run=1`, pressed Run on the form, and
  confirmed the playground reloaded with the Custom HTML Windows source intact
  and console output present (no URL-length error). `make deploy` pushed the
  updated build to the Miyoo Mini Plus.
- RNT2 verification: created lightweight tags `v0.1.0` (`6079d1c`) and
  `v0.2.2` (`d02896b`); `make release-notes` regenerated
  `dist/NaviNet-v0.2.2.md` with a `## Changes since v0.1.0` feature/fix list
  (release/doc-only commits filtered) while preserving the 0.2.2 zip hash and
  `sha256sum -c` verification. `--since v0.1.0`, empty-baseline (`--since HEAD`)
  and invalid-ref error paths verified; future baseline selection against
  `v0.2.2` checked with a temporary versioned zip copy.
- Idle CPU is ~0 ticks (rendering is skipped when nothing changed).
