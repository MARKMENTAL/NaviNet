# Third-party components

NaviNet's own code is intended to be permissively licensed. The components
below are vendored or bundled as the engine gets built out.

## In use (M0)

| Component | Version | License | Use |
|---|---|---|---|
| Miyoo toolchain | shauninman `miyoomini-toolchain-buildroot` v0.0.3 (GCC 8.3, glibc 2.28) | GPLv3 with GCC runtime exception | Cross-compiler; not redistributed in releases |
| VGA 8×16 bitmap font | Debian `console-setup` `Lat15-VGA16.psf.gz` | Public-domain VGA glyphs | M0 diagnostic text |

## Planned

| Component | Version | License | Use |
|---|---|---|---|
| [Gumbo](https://github.com/google/gumbo-parser) | 0.10.x / pinned commit | Apache-2.0 | HTML5-tolerant parser |
| [mbedTLS](https://www.trustedfirmware.org/projects/mbed-tls/) | 3.6 LTS | Apache-2.0 | TLS 1.2/1.3 |
| [stb_image](https://github.com/nothings/stb) | pinned | Public domain / MIT | PNG, JPEG, GIF, BMP decoding |
| [miniz](https://github.com/richgel999/miniz) | pinned | MIT | gzip/deflate (optional) |
| [Terminus Font](https://terminus-font.sourceforge.net/) | 4.49 or later | SIL OFL 1.1 | Browser bitmap fonts (M1) |
| CA root store | [curl.se/ca](https://curl.se/ca/) | MPL-2.0 (bundle) | TLS trust anchors |

Nothing GPL is linked into the browser itself; GPL toolchain output is used
only to build. Release binaries link libc/libm dynamically against the device
glibc 2.28.
