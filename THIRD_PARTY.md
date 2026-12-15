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
| [Gumbo](https://github.com/google/gumbo-parser) | 0.10.1 | Apache-2.0 | HTML5-tolerant parser. Vendored sources in `third_party/gumbo/src`; license in `third_party/gumbo/COPYING` and `app/licenses/Gumbo-COPYING.txt`. |
| [stb_image](https://github.com/nothings/stb) | v2.34 | Public domain / MIT | PNG, GIF (first frame), JPEG, BMP decoding. Vendored header `third_party/stb/stb_image.h`; license in `third_party/stb/LICENSE` and `app/licenses/stb_image-LICENSE.txt`. |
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
- Gumbo 0.10.1:
  `28463053d44a5dfbc4b77bcf49c8cee119338ffa636cc17fc3378421d714efad`
- stb_image v2.34:
  `dfc2aadda6295f67f677587773f25e5bf8c8ad427ed0db7c518525c91e72e020`

Regenerate/update vendor sources with `make fonts`, `make fetch-mbedtls`,
`make fetch-gumbo` and `make fetch-stb`.

Nothing GPL-incompatible is linked into the browser. The GPLv3 toolchain is
used only as a build tool; release binaries link libc/libm dynamically against
the device glibc 2.28. The full license texts for NaviNet and all bundled
components ship in `app/licenses/`. The bundled Nerd Font files are rasterized
into BMP-only bitmap tables (supplementary-plane Material Design icons are
omitted); source TTF/OTF files live in `nerd-fonts/` for regeneration.
