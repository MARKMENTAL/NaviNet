#!/bin/sh
# Host-side M0 checks: input decoding and the 180-degree framebuffer blit.
set -eu

ROOT=$(CDPATH= cd -- "$(dirname "$0")/.." && pwd)
cd "$ROOT"
make -s host

mkdir -p build/host
truncate -s $((640 * 480 * 4)) build/host/fb.raw

NAVINET_FB=build/host/fb.raw NAVINET_AUTOSHOT=1 \
    NAVINET_SHOT=build/host/screen.ppm \
    build/host/navinet >/dev/null

python3 - <<'PY'
from PIL import Image

shot = Image.open("build/host/screen.ppm").convert("RGB")
raw = open("build/host/fb.raw", "rb").read()
assert len(raw) == 640 * 480 * 4, len(raw)

fb = Image.frombytes("RGBA", (640, 480), raw, "raw", "BGRA").convert("RGB")
expected = shot.rotate(180)
if fb.tobytes() != expected.tobytes():
    fb.save("build/host/fb.png")
    expected.save("build/host/fb-expected.png")
    raise SystemExit("framebuffer 180-degree blit mismatch")

print("test_fb: ok (logical shot rotated 180 matches fb memory)")
PY

./build/host/test_input
./build/host/test_text
./build/host/test_layout
./build/host/test_browser
./build/host/test_url
./build/host/test_charset
./build/host/test_html
./build/host/test_html_arena
./build/host/test_async_load
./build/host/test_desktop
./build/host/test_foundation
./build/host/test_image
./build/host/test_table
./build/host/test_form
./build/host/test_bookmarks
./build/host/test_render
./build/host/test_textsize
./build/host/test_theme
./build/host/test_font
./build/host/test_find
./build/host/test_dmfm
./build/host/test_crs
./build/host/test_crs2
./build/host/test_crs3
./build/host/test_http
./build/host/test_image_view
./build/host/test_offline_pages
./build/host/test_crs4
./build/host/test_crs5
./build/host/test_stream_image
