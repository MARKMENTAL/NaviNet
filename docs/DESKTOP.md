# NaviNet Desktop (Linux / Motif)

NaviNet has a Linux desktop frontend built with **libmotif (Motif 2.3)**. It reuses
the same HTML parser, document arena, layout engine, image codecs, networking,
forms, CRustScript VM, themes and fonts as the Miyoo Mini Plus build.

![NaviNet desktop Motif window](desktop.png)

The chrome uses native Motif widgets arranged in a Netscape Communicator 4.x
inspired layout: menu bar, beveled icon toolbar, editable location bar with
history dropdown, personal toolbar, page viewport with Motif scrollbar, and a
classic status bar. Page content is rendered by NaviNet's existing canvas engine
into an `XmDrawingArea`.

## Build

The desktop target is separate from the Miyoo ARM build and requires system
Motif/X11 development packages (Debian/Ubuntu names):

```sh
sudo apt install libmotif-dev libx11-dev libxt-dev libxext-dev
make desktop
./build/desktop/navinet
```

`make desktop` builds `build/desktop/navinet`; `make desktop-smoke` checks the
binary version. `make host` / `make test-host` and the ARM target are unchanged.

## Run

```sh
./build/desktop/navinet [--url URL] [--geometry 800x600] [--timeout MS] [--insecure]
```

The window is resizable (default 800×600). Desktop data uses XDG-style defaults,
all overridable with the existing environment variables:

- `NAVINET_DATA_DIR` or `$XDG_DATA_HOME/navinet` (fallback
  `~/.local/share/navinet`) — settings, bookmarks and runtime data.
- `NAVINET_DOWNLOAD_DIR` or `~/Downloads/NaviNet` — downloads.
- `NAVINET_PAGES_DIR` or `<data-dir>/pages` — `navinet://pages/...` offline files.
- `NAVINET_CA_BUNDLE` or `app/res/cacert.pem`, `res/cacert.pem`,
  executable-relative `res/cacert.pem` / `../share/navinet/cacert.pem`, or
  `<data-dir>/cacert.pem` — TLS CA bundle.

## Features

- Cooperative incremental loading for HTTP pages, images, external scripts and
  downloads (shared with LDR1), including Stop/cancel.
- Motif menus: File, Edit, View, Go, NaviNet, Help.
- Toolbar: Back, Forward, Reload, Home, Search, Start, Bookmarks, Download,
  Stop, Security, Settings, with original NaviNet pixel icons.
- Editable location bar with Enter/Go navigation and history dropdown.
- Personal toolbar shortcuts for Bookmarks, Start Page, Playground, Settings and
  Offline Pages.
- Mouse hover/click on links, controls and images; wheel and scrollbar scrolling.
- Native Motif dialogs for text/password/textarea form editing, select option
  popups, Find with highlighted matches, About, Controls and Security info.
- CRustScript scripts, DOM events, timers, settings, themes and fonts work as on
  the handheld.
- Direct and inline image viewer with drag pan, wheel/`+`/`-` zoom, `0` Fit/100%,
  and Esc/Back close.
- File > Download Page / toolbar Download saves through the cooperative download
  job; Ctrl+S does the same.

## Keyboard shortcuts

| Shortcut | Action |
|---|---|
| Alt+Left / Alt+Right | Back / Forward |
| Ctrl+R or F5 | Reload |
| Ctrl+L | Focus/select the location field |
| Ctrl+F | Open Find dialog |
| Ctrl+G | Find next match |
| Esc | Stop loading, or close the image viewer/find |
| Ctrl+D | Toggle bookmark |
| Ctrl+S | Download current page |
| Ctrl+Q | Quit |
| Arrows / PageUp / PageDown / Home / End | Scroll the page |

## Architecture

- `src/ui/session.{c,h}` — shared navigation/internal-page/offline/HTTP load and
  download orchestration used by both the Miyoo `main.c` and the desktop
  frontend.
- `src/ui/browser.{c,h}` — desktop mode renders only page content and adds
  coordinate mouse/click/scroll, native form editing, find, viewer, navigation
  and chrome-state accessors. Default handheld behavior is unchanged.
- `src/desktop/desktop_controller.{c,h}` — platform-independent desktop action
  state and session synchronization.
- `src/desktop/motif_ui.{c,h}` — Motif widgets, menus, toolbars, dialogs, Xt
  timer/input event loop and page-area events.
- `src/desktop/x11_surface.{c,h}` — canvas → `XImage` presentation for the
  drawing area (direct 32-bit TrueColor fast path, conversion fallback).
- `src/desktop/icons.{c,h}` — original 24×24 Xlib-drawn toolbar icons and
  NaviNet emblem (no Netscape assets).
- `src/desktop/main.c` — desktop CLI, XDG paths and CA lookup.

All Motif/X11 code lives under `src/desktop/` and is excluded from the ARM and
Miyoo host builds. The desktop build is single-threaded and uses DMFM for
first-party allocations; Motif/X11 libraries are system dependencies, not
bundled in the release zip.

## Verification

- `make test-host` runs 31 host suites, including `test_desktop` (desktop browser
  APIs, page-only rendering, link/form/select/scroll/find/text-size/controller
  behavior); all pass normal and with `NAVINET_DMFM_GUARD=1`.
- `make desktop` builds warning-clean with Motif 2.3.8 on Debian 13.
- Manual X11 verification: start page and local HTTP page with images, external
  CRustScript, links, form editing/submission, select popup, find highlighting,
  download, history Back, and window resize were exercised with XTest input and
  `import` screenshots. The device build was regression-tested after extracting
  the shared session (Red Onion async page autoshot exit 0, DMFM `live=0`).

## Limitations

- No printing or page-text selection/copy yet; text editing dialogs are native
  Motif text widgets (password fields are not masked).
- Desktop uses the same bounded HTML 3.2 / CSS-free engine and has the same
  rendering/scripting limitations as the handheld build.
- Offline/internal page loads remain synchronous; network page/asset/download
  jobs are cooperative.
