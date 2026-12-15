# Third-party components

NaviNet's own code is intended to be permissively licensed. The components
below are vendored or bundled as the engine gets built out.

## In use

| Component | Version | License | Use |
|---|---|---|---|
| Miyoo toolchain | shauninman `miyoomini-toolchain-buildroot` v0.0.3 (GCC 8.3, glibc 2.28) | GPLv3 with GCC runtime exception | Cross-compiler; not redistributed in releases |
| [Terminus Font](https://terminus-font.sourceforge.net/) | 4.49.1 | SIL OFL 1.1 | Browser bitmap fonts (sizes 8×16, 12×24, 16×32; regular + bold). Generated data lives in `src/text/fonts_data.c`; license text is copied to `app/licenses/`. |
| VGA 8×16 bitmap font | Debian `console-setup` `Lat15-VGA16.psf.gz` | Public-domain VGA glyphs | M0 diagnostic screen and `canvas_text` helper |

Terminus 4.49.1 tarball SHA-256:
`d961c1b781627bf417f9b340693d64fc219e0113ad3a3af1a3424c7aa373ef79`

## Planned

| Component | Version | License | Use |
|---|---|---|---|
| [Gumbo](https://github.com/google/gumbo-parser) | pinned release | Apache-2.0 | HTML5-tolerant parser |
| [mbedTLS](https://www.trustedfirmware.org/projects/mbed-tls/) | 3.6 LTS | Apache-2.0 | TLS 1.2/1.3 |
| [stb_image](https://github.com/nothings/stb) | pinned | Public domain / MIT | PNG, JPEG, GIF, BMP decoding |
| [miniz](https://github.com/richgel999/miniz) | pinned | MIT | gzip/deflate (optional) |
| CA root store | [curl.se/ca](https://curl.se/ca/) | MPL-2.0 (bundle) | TLS trust anchors |

Nothing GPL is linked into the browser itself; GPL toolchain output is used
only to build. Release binaries link libc/libm dynamically against the device
glibc 2.28.
