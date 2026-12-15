# Device notes

Facts collected from the Miyoo Mini Plus running OnionOS 4.4.0 beta
(2026-01-20 build). Keep this file updated when new quirks are found.

## Access

```sh
sshpass -p 'REDACTED_PASSWORD' ssh root@REDACTED_DEVICE_HOST
```

SSH is provided by the OnionOS dropbear setup. The device gets its address over
Wi-Fi (`wlan0`), has working DNS, and `ntpd` exists. The clock was correct at
the time of testing (important for TLS certificate validation).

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
global hotkeys.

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

- `libcurl` from crosware works, but the device has **no CA certificate
  bundle**; `curl` fails with a cert-path error unless `-k` is used. NaviNet
  will ship its own root store.
- HTTPS to common sites works with TLS 1.2. mbedTLS 3.x will add TLS 1.3.
- `example.com`, `info.cern.ch`, Hacker News, `lite.duckduckgo.com`,
  `wiby.me` were reachable during bring-up.
- 68k.news failed the crosware curl CA path check; retest with our TLS stack.

## Performance notes

- M1 demo page on the device: ~2.3 MB RSS, ~220 KB binary.
- The browser skips rendering when nothing changed, so an idle page costs
  almost no CPU. Continuous full-screen scrolling at 30 fps (640×480 canvas +
  180° blit) measured 124 CPU ticks over 5 seconds, roughly 25% of one
  Cortex-A7 core. Dirty-rect updates and partial redraw are the next
  optimization.
