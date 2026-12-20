# NaviNet Desktop (Linux / Motif)

NaviNet has a Linux desktop frontend built with **libmotif (Motif 2.3)**. It reuses
the same HTML parser, document arena, layout engine, image codecs, networking,
forms, CRustScript VM, themes and fonts as the Miyoo Mini Plus build.

| Desktop window | Inline form editing |
|:---:|:---:|
| ![NaviNet desktop Motif window](desktop.png) | ![Desktop inline form editing with selected textarea text](desktop-inline-edit.png) |
| **Theme & Nerd fonts** | **Image viewer** |
| ![Desktop with Dracula theme and Nerd font glyphs](desktop-theme.png) | ![Desktop image viewer showing the NaviNet logo](desktop-viewer.png) |

![Hacker News rendered in NaviNet desktop](desktop-hacker-news.png)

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

`make desktop` builds `build/desktop/navinet` and copies the TLS CA bundle to
`build/desktop/res/cacert.pem`; `make desktop-smoke` checks the binary version.
`make host` / `make test-host` and the ARM target are unchanged.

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
- CA bundle lookup: `NAVINET_CA_BUNDLE`, then `<exe-dir>/res/cacert.pem`
  (installed by `make desktop`), executable-relative repo paths such as
  `../../app/res/cacert.pem`, `../share/navinet/cacert.pem`, current-directory
  `app/res/cacert.pem`/`res/cacert.pem`, or `<data-dir>/cacert.pem`. If moving
  the binary, copy `res/` beside it or set `NAVINET_CA_BUNDLE`.

## Features

- Cooperative incremental loading for HTTP pages, images, external scripts and
  downloads (shared with LDR1), including Stop/cancel.
- Motif menus: File, Edit, View, Go, NaviNet, Help.
- Toolbar: Back, Forward, Reload, Home, Search, Start, Bookmarks, Download,
  Stop, Security, Settings, with original NaviNet pixel icons and the same
  Sunset Brass NaviNet logo used by the handheld top bar (alpha-composited over
  the current chrome color).
- Editable location bar with Enter/Go navigation and history dropdown.
- Personal toolbar shortcuts for Bookmarks, Start Page, Playground, Settings and
  Offline Pages.
- Mouse hover/click on links, controls and images; wheel and scrollbar scrolling.
- Inline page form editing: click text/password/textarea fields for a blinking
  canvas caret, click-to-position, mouse click-drag text selection, keyboard
  editing and Shift-selection, Tab/Shift+Tab
  field navigation, Enter/Esc, password masking and multiline textarea
  wrapping/scrolling. No desktop edit dialog is used; native Motif dialogs remain
  for select option popups, Find with highlighted matches, About, Controls and
  Security info.
- Clipboard support: Ctrl+C/X/V/A in location/find fields, inline page form
  fields, Edit menu Cut/Copy/Paste/Select All, X11 CLIPBOARD interop with
  external apps, and click-drag page text selection with canvas highlighting;
  Ctrl+C copies selected inline text or selected page text (or the hovered/page
  URL when nothing is selected).
- CRustScript scripts, DOM events, timers, settings, themes and fonts work as on
  the handheld. Changing the browser theme (start-page theme links/settings)
  recolors the Motif chrome: menu/toolbar/status backgrounds, text, accent and
  focus colors, text-field backgrounds/borders, scrollbar trough/thumb, and
  regenerates toolbar icons/logo against the new background.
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
| Ctrl+C / Ctrl+X | Copy / cut selected text (or copy page/link URL when no page selection) |
| Ctrl+V | Paste into the focused text field/dialog |
| Ctrl+A | Select all text in the focused field or the page |
| Arrows / PageUp / PageDown / Home / End | Scroll the page |

## Architecture

- `src/ui/session.{c,h}` — shared navigation/internal-page/offline/HTTP load and
  download orchestration used by both the Miyoo `main.c` and the desktop
  frontend.
- `src/ui/browser.{c,h}` — desktop mode renders only page content and adds
  coordinate mouse/click/scroll, inline form editing/caret/selection, find,
  viewer, navigation and chrome-state accessors. The shared inline form editor
  (`browser_inline_edit_*`) also powers the Miyoo block-cursor, hold-A selection
  mode and in-app clipboard workflow (MSCI1); desktop behavior is unchanged.
- `src/desktop/desktop_controller.{c,h}` — platform-independent desktop action
  state and session synchronization.
- `src/desktop/motif_ui.{c,h}` — Motif widgets, menus, toolbars, dialogs, Xt
  timer/input event loop and page-area events.
- `src/desktop/x11_surface.{c,h}` — canvas → `XImage` presentation for the
  drawing area (direct 32-bit TrueColor fast path, conversion fallback).
- `src/desktop/clipboard.{c,h}` — X11 CLIPBOARD owner/request handling for
  copy/paste with Motif widgets and external X clients.
- `src/desktop/icons.{c,h}` — original 24×24 Xlib-drawn theme-aware toolbar
  icons plus the 26×26 Sunset Brass NaviNet logo built from
  `src/ui/chrome_logo_data.h` (no Netscape assets).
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
- Manual X11 verification: start page, local HTTP and local HTTPS pages with
  inline BMP/JPEG/PNG/GIF images, direct HTTPS PNG viewer, external CRustScript,
  links, form editing/submission, select popup, find highlighting, download,
  history Back, and window resize were exercised with XTest input and `import`
  screenshots. Launching from `/tmp` with no environment overrides found
  `build/desktop/res/cacert.pem` and negotiated TLS 1.3 with `example.com`.
- Theme/logo verification: default dark theme, Dracula and Gruvbox Light
  screenshots confirmed the Sunset Brass logo replaces the old drawn N, and
  changing theme from a start-page/settings link recolored chrome, fields,
  scrollbar, icons and logo background at runtime without restart.
- Clipboard verification: click-drag page selection + Ctrl+C was read by an
  external X11 CLIPBOARD client, an external client's text pasted via Ctrl+V
  into the location field, and Ctrl+C from the location field was retrieved
  externally.
- Inline editing is covered by `test_desktop` engine checks (click focus,
  click-drag selection, insertion/deletion, UTF-8 byte movement, selection, password masking,
  textarea newline/scrolling, Tab commit, cancel and caret blink). A scrolled
  textarea regression test verifies inline text/caret render in viewport space
  inside the field at nonzero page scroll, click-to-caret maps correctly after
  scrolling, and page scrolling while active keeps content anchored; the desktop
  Motif build compiles cleanly with the dialog removed.
- The device build was regression-tested after extracting the shared session
  (Red Onion async page autoshot exit 0, DMFM `live=0`).

## Limitations

- No printing yet; inline password fields display masked glyphs, and clipboard
  text is capped at ~200 KB per copy.
- Desktop uses the same bounded HTML 3.2 / CSS-free engine and has the same
  rendering/scripting limitations as the handheld build.
- Offline/internal page loads remain synchronous; network page/asset/download
  jobs are cooperative.
