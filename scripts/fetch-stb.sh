#!/bin/sh
# Refresh the vendored stb_image single-header decoder (pinned SHA-256).
set -eu

ROOT=$(CDPATH= cd -- "$(dirname "$0")/.." && pwd)
DEST="$ROOT/third_party/stb"
URL="https://raw.githubusercontent.com/nothings/stb/master/stb_image.h"
SHA256="dfc2aadda6295f67f677587773f25e5bf8c8ad427ed0db7c518525c91e72e020"

mkdir -p "$DEST"
curl -fsSL --retry 3 -o "$DEST/stb_image.h" "$URL"
if [ -n "$SHA256" ]; then
    echo "$SHA256  $DEST/stb_image.h" | sha256sum -c -
fi
curl -fsSL --retry 3 -o "$DEST/LICENSE" "https://raw.githubusercontent.com/nothings/stb/master/LICENSE"
echo "updated $DEST/stb_image.h"
