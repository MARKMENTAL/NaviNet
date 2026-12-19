#!/bin/sh
# Refresh the vendored spng PNG decoder (pinned SHA-256).
set -eu

ROOT=$(CDPATH= cd -- "$(dirname "$0")/.." && pwd)
CACHE="$ROOT/.toolchain/libspng-0.7.4.tar.gz"
DEST="$ROOT/third_party/spng"
URL="https://github.com/randy408/libspng/archive/refs/tags/v0.7.4.tar.gz"
SHA256="47ec02be6c0a6323044600a9221b049f63e1953faf816903e7383d4dc4234487"

mkdir -p "$ROOT/.toolchain"
if [ ! -f "$CACHE" ]; then
    echo "downloading libspng 0.7.4"
    curl -fL --retry 3 -o "$CACHE" "$URL"
fi
echo "$SHA256  $CACHE" | sha256sum -c -

TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT
tar -xzf "$CACHE" -C "$TMP"
SRC="$TMP/libspng-0.7.4"
mkdir -p "$DEST"
cp "$SRC/spng/spng.c" "$SRC/spng/spng.h" "$DEST/"
cp "$SRC/LICENSE" "$SRC/README.md" "$DEST/"
echo "updated $DEST"
