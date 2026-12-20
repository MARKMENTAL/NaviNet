# Third-party components

NaviNet is licensed under the GNU General Public License, version 3
(GPL-3.0). See `LICENSE` at the repository root and
`app/licenses/NaviNet-GPL-3.0.txt` in packaged builds.

The vendored and bundled third-party components below are compatible with
GPLv3 redistribution and are used under their respective licenses.

## In use

| Component | Version | License | Use |
|---|---|---|---|
| Miyoo toolchain | shauninman `miyoomini-toolchain-buildroot` v0.0.3 (GCC 8.3, glibc 2.28) | GPLv3 with GCC runtime exception | Cross-compiler; not redistributed in releases |
| [mbedTLS](https://www.trustedfirmware.org/projects/mbed-tls/) | 3.6.2 | Apache-2.0 | TLS 1.2/1.3 and X.509 verification. Vendored sources in `third_party/mbedtls/library` and `include`; `LICENSE` alongside. |
| [libjpeg-turbo](https://github.com/libjpeg-turbo/libjpeg-turbo) | 3.2.2 | IJG License / BSD-3-Clause | C-only streaming JPEG decoder with DCT downscaling; SIMD and encoder tools are not vendored/built. Sources in `third_party/libjpeg-turbo/src`; license in `third_party/libjpeg-turbo/LICENSE.md`, `README.ijg` and `app/licenses/libjpeg-turbo-LICENSE.md` / `app/licenses/libjpeg-turbo-README.ijg`. |
| [spng](https://github.com/randy408/libspng) | 0.7.4 | BSD-2-Clause / libpng-2.0 | Streaming PNG decoder (progressive scanline, Adam7 interlace, palette/tRNS, 16-bit). Vendored in `third_party/spng/`; license in `third_party/spng/LICENSE` and `app/licenses/spng-LICENSE.txt`. |
| [zlib](https://github.com/madler/zlib) | 1.4 | zlib License | Inflate/deflate runtime required by spng's single-object decoder; vendored in `third_party/zlib/`; license in `third_party/zlib/LICENSE` and `app/licenses/zlib-LICENSE.txt`. |
| first-party GIF/BMP decoders | NaviNet | GPLv3 | Streaming GIF first-frame (LZW/interlace/transparency) and BMP (palette/bitfields/top-down) decoders in `src/image/image_gif.c` and `src/image/image_bmp.c`. |
| first-party HTML parser | NaviNet | GPLv3 | Direct-to-document chunk-arena HTML tokenizer/parser (`src/doc/arena.*`, `src/html/html_tokenizer.c`, `src/html/html_entities.c`, `src/html/html_parse.c`), replacing Gumbo. |
| CA root bundle | Mozilla bundle via [curl.se/ca](https://curl.se/ca/) dated 2026-12-03 (113 certs) | MPL-2.0 | TLS trust anchors, `app/res/cacert.pem`; license in `app/licenses/MPL-2.0.txt` |
| [Terminus Font](https://terminus-font.sourceforge.net/) | 4.49.1 | SIL OFL 1.1 | Browser bitmap fonts (sizes 8×16, 12×24, 16×32; regular + bold). Generated data lives in `src/text/fonts_data.c`; license text is in `app/licenses/`. |
| VGA 8×16 bitmap font | Debian `console-setup` `Lat15-VGA16.psf.gz` | Public-domain VGA glyphs | M0 diagnostic screen and `canvas_text` helper |
| [ProggyClean CE Nerd Font](https://github.com/ryanoasis/nerd-fonts) | 3.5.1 (based on ProggyClean) | MIT | Selectable page font / Nerd glyphs; source in `nerd-fonts/`, generated bitmaps in `src/text/nerd_fonts_data.c`; notice/license in `app/licenses/NerdFonts-NOTICE.txt` and `ProggyClean-MIT.txt` |
| [BigBlueTermPlus Nerd Font](https://github.com/ryanoasis/nerd-fonts) | 3.4.0 | CC BY-SA 4.0 (GPLv3-compatible) | Selectable page font / Nerd glyphs; source in `nerd-fonts/`, generated bitmaps in `src/text/nerd_fonts_data.c`; notice/license in `app/licenses/NerdFonts-NOTICE.txt` and `BigBlueTermPlus-CC-BY-SA-4.0.txt` |
| [DepartureMono Nerd Font](https://github.com/ryanoasis/nerd-fonts) | 3.5.1 | SIL OFL 1.1 | Selectable page font / Nerd glyphs; source in `nerd-fonts/`, generated bitmaps in `src/text/nerd_fonts_data.c`; notice/license in `app/licenses/NerdFonts-NOTICE.txt` and `DepartureMono-OFL.txt` |
| `themes.toml` color palettes | project-supplied | GPLv3 | Terminal-style page/chrome color themes; generated data in `src/ui/themes_data.c` |

Pinned tarball hashes:

- Terminus 4.49.1:
  `d961c1b781627bf417f9b340693d64fc219e0113ad3a3af1a3424c7aa373ef79`
- mbedTLS 3.6.2:
  `8b54fb9bcf4d5a7078028e0520acddefb7900b3e66fec7f7175bb5b7d85ccdca`
- libjpeg-turbo 3.2.2:
  `4472c52069c5e42ceb073ecf56cfb88c832227c7e04a6d2b53fe32cd47c7e4d9`
- libspng 0.7.4:
  `47ec02be6c0a6323044600a9221b049f63e1953faf816903e7383d4dc4234487`
- zlib 1.4:
  `4331355048e286908260fdbeaa0b8cf75ceaf2907c75855a093a6487c7032aaa`

Regenerate/update vendor sources with `make fonts`, `make fetch-mbedtls`,
`make fetch-jpeg`, `make fetch-spng` and `make fetch-zlib`.

The optional Linux/Motif desktop frontend links dynamically against the system
Motif (`libXm`) and X11/Xt/Xext libraries at build time; these are not vendored
or included in the Miyoo release package. Motif is distributed under its own
permissive license (LGPL-2+ for Motif/libmotif); X11/Xt/Xext are MIT-style.
The Miyoo ARM target does not link these libraries.

Nothing GPL-incompatible is linked into the browser. The GPLv3 toolchain is
used only as a build tool; release binaries link libc/libm dynamically against
the device glibc 2.28. The full license texts for NaviNet and all bundled
components ship in `app/licenses/`. The bundled Nerd Font files are rasterized
into BMP-only bitmap tables (supplementary-plane Material Design icons are
omitted); source TTF/OTF files live in `nerd-fonts/` for regeneration.
