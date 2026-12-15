# NaviNet

A small, from-scratch web browser for the **Miyoo Mini Plus** running
**OnionOS 4.4**. It targets the retro web: HTML 3.2 pages with tables, images,
forms, and presentational markup. No JavaScript, no modern CSS engine, no SDL.

```
  640x480 fbdev ──► 180° dirty-rect blit
        ▲
   gamepad evdev ──► virtual pointer + on-screen keyboard
        ▲
   HTML 3.2 ──► Gumbo DOM ──► style ──► box layout ──► display list
        ▲
   HTTP/1.1 + mbedTLS ──► bundled CA roots
```

## Status

**M0: framebuffer and input bring-up.** The current binary is a diagnostic
screen, not a browser yet. It proves:

- cross-compilation with the OnionOS toolchain (GCC 8.3, glibc 2.28),
- `/dev/fb0` mapping at 640×480×32bpp with the 180° panel rotation,
- raw evdev input without grabbing the device (keymon keeps working),
- screenshot capture to PPM and the OnionOS Apps entry.

The roadmap and architecture notes are in [`docs/PLAN.md`](docs/PLAN.md).

## Build

```sh
make fetch-toolchain   # downloads GCC 8.3 / glibc 2.28 into .toolchain/
make                   # cross-compiles build/arm/navinet
make icon              # generates app/icon.png
make package           # copies the binary into app/
```

Host-side checks (no device, no framebuffer needed):

```sh
make host-smoke        # renders build/host/screen.png from a fake 640x480 fb
make test-host         # input keymap + 180° blit regression checks
```

## Install and run

The device is reachable over SSH (see `AGENTS.md`).

```sh
make deploy            # copies app/ to /mnt/SDCARD/App/NaviNet
make run               # runs it via SSH with MainUI suspended; MENU exits
make shot              # autoshot mode + pulls build/shot/shot.png
```

Or copy `dist/NaviNet/` (from `make dist`) to `/mnt/SDCARD/App/NaviNet/` on the
SD card, then launch **Apps → NaviNet**.

## Controls (M0 test screen)

| Button | Action |
|---|---|
| MENU | Quit |
| START | Toggle the 180° rotation |
| SELECT | Save `data/shot.ppm` |
| Any key | Shown as the last keycode on screen |

## Device notes

- The panel is mounted 180° rotated; the logical backbuffer is normal reading
  orientation and rotated when blitted.
- Buttons are raw evdev: A=space, B=leftctrl, X=leftshift, Y=leftalt,
  SELECT=rightctrl, START=enter, MENU=esc. Full map in `src/platform/input.h`.
- `keymon` continues to handle OnionOS hotkeys; NaviNet does not grab input.
- Apps live in `/mnt/SDCARD/App/<name>/` with a `config.json` and `launch.sh`.

## Planned controls (browser)

Virtual pointer with the D-pad; A clicks; B back; Y opens the address bar and
on-screen keyboard; L1/R1 scroll; SELECT+L1/R1 page; START reload; MENU home;
SELECT+MENU quit. See `docs/PLAN.md`.

## Third-party

- Toolchain: [shauninman/miyoomini-toolchain-buildroot](https://github.com/shauninman/miyoomini-toolchain-buildroot) v0.0.3 (GCC 8.3, glibc 2.28).
- Gumbo, mbedTLS, and the bitmap font will be vendored under `third_party/`
  as the engine comes online. See `THIRD_PARTY.md`.
- The M0 diagnostic font is the VGA 8×16 PSF extracted from Debian's
  `console-setup` fonts (public-domain VGA glyphs).

## License

TBD for the project as a whole; third-party licenses are listed in
`THIRD_PARTY.md`. NaviNet's original code is intended to be permissive.
