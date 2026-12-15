#!/bin/sh
# Refresh the vendored Gumbo 0.10.1 parser sources (pinned tarball SHA-256).
set -eu

ROOT=$(CDPATH= cd -- "$(dirname "$0")/.." && pwd)
CACHE="$ROOT/.toolchain/gumbo-0.10.1.tar.gz"
DEST="$ROOT/third_party/gumbo"
URL="https://github.com/google/gumbo-parser/archive/refs/tags/v0.10.1.tar.gz"
SHA256="28463053d44a5dfbc4b77bcf49c8cee119338ffa636cc17fc3378421d714efad"

mkdir -p "$ROOT/.toolchain"
if [ ! -f "$CACHE" ]; then
    echo "downloading Gumbo 0.10.1"
    curl -fL --retry 3 -o "$CACHE" "$URL"
fi
echo "$SHA256  $CACHE" | sha256sum -c -

TMP=$(mktemp -d)
tar -xzf "$CACHE" -C "$TMP"
rm -rf "$DEST/src"
mkdir -p "$DEST"
cp -r "$TMP/gumbo-parser-0.10.1/src" "$DEST/src"
cp "$TMP/gumbo-parser-0.10.1/COPYING" "$DEST/COPYING"
rm -rf "$TMP"
echo "updated $DEST"
