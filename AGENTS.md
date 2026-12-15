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

A from-scratch C browser for HTML 3.2 pages. M0 is framebuffer/input bring-up;
see `docs/PLAN.md` for the full architecture, feature scope and roadmap.

## Layout

```
src/main.c             M0 diagnostic screen + event loop
src/platform/          fbdev, evdev, logging
src/canvas/            clipping canvas, 8x16 bitmap font, PPM screenshots
app/                   OnionOS app folder (config.json, launch.sh, icon.png)
scripts/               toolchain, deploy, run, screenshot, icon generation
docs/                  device notes and plan
```

## Build / deploy

```sh
make fetch-toolchain   # GCC 8.3 / glibc 2.28 into .toolchain/ (pinned SHA-256)
make                   # cross build: build/arm/navinet
make host-smoke        # host build + PPM/PNG screenshot, no device needed
make package           # copy binary into app/
make deploy            # scp app/ -> /mnt/SDCARD/App/NaviNet
make run               # run over SSH with MainUI stopped; MENU exits
make shot              # autoshot on device + pull build/shot/shot.png
make dist              # dist/NaviNet.zip
```

The binary must stay compatible with glibc 2.28. Only libc/libm may be linked
dynamically; vendor everything else statically.

## Device facts (verified)

- `/dev/fb0` is 640x480, 32bpp XRGB, stride 2560. The panel is mounted upside
  down: keep a logical backbuffer and rotate dirty rows when blitting.
- Input is raw evdev on `/dev/input/event0`; do not use `EVIOCGRAB` (keymon
  needs the device). A=space, B=leftctrl, X=leftshift, Y=leftalt,
  SELECT=rightctrl, START=enter, MENU=esc. Full map in `src/platform/input.h`.
- Apps are `/mnt/SDCARD/App/<Name>/` with `config.json` (relative `icon` and
  `iconsel` work; 74x74 PNG) and `launch.sh`. OnionOS suspends MainUI while the
  app runs. When testing over SSH, do `killall -STOP MainUI` / `-CONT` around it.
- No CA certificate bundle is installed on the device; NaviNet will ship one.
- Screenshot helper: `make shot` runs `NAVINET_AUTOSHOT=1` and pulls the PPM.

## Conventions

- C11, warnings clean (`-Wall -Wextra ...`), no SDL, no JavaScript.
- Keep the framebuffer and browser engine separate; the host build must render
  to a plain file for tests.
- All app writes go under `app/data/` on the device (logs, screenshots,
  bookmarks later).
- Prefer bitmap fonts and 1-bit glyph blits; this device has no GPU.

