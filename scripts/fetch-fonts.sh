#!/bin/sh
# Download Terminus 4.49.1 BDFs and regenerate src/text/fonts_data.c.
set -eu

ROOT=$(CDPATH= cd -- "$(dirname "$0")/.." && pwd)
CACHE="$ROOT/.toolchain/fonts"
URL="https://sourceforge.net/projects/terminus-font/files/terminus-font-4.49/terminus-font-4.49.1.tar.gz/download"
SHA256="d961c1b781627bf417f9b340693d64fc219e0113ad3a3af1a3424c7aa373ef79"

mkdir -p "$CACHE"
ARCHIVE="$CACHE/terminus-font-4.49.1.tar.gz"
if [ ! -f "$ARCHIVE" ]; then
    echo "downloading Terminus 4.49.1"
    curl -fL --retry 3 -o "$ARCHIVE" "$URL"
fi
if [ -n "$SHA256" ]; then
    echo "$SHA256  $ARCHIVE" | sha256sum -c -
fi
rm -rf "$CACHE/terminus-font-4.49.1"
tar -xzf "$ARCHIVE" -C "$CACHE"

python3 "$ROOT/scripts/gen-fonts.py" \
    --bdf-dir "$CACHE/terminus-font-4.49.1" \
    --out "$ROOT/src/text/fonts_data.c"
