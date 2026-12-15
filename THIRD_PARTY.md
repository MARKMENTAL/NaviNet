# Third-party components

NaviNet's own code is intended to be permissively licensed. The components
below are vendored or bundled as the engine gets built out.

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

## Planned

| Component | Version | License | Use |
|---|---|---|---|
| [miniz](https://github.com/richgel999/miniz) | pinned | MIT | gzip/deflate (optional) |

Nothing GPL is linked into the browser itself; GPL toolchain output is used
only to build. Release binaries link libc/libm dynamically against the device
glibc 2.28.
