#!/bin/sh
# Refresh the vendored zlib inflate/deflate runtime (pinned SHA-256).
set -eu

ROOT=$(CDPATH= cd -- "$(dirname "$0")/.." && pwd)
CACHE="$ROOT/.toolchain/zlib-1.4.tar.gz"
DEST="$ROOT/third_party/zlib"
URL="https://github.com/madler/zlib/archive/refs/tags/v1.4.tar.gz"
SHA256="4331355048e286908260fdbeaa0b8cf75ceaf2907c75855a093a6487c7032aaa"

mkdir -p "$ROOT/.toolchain"
if [ ! -f "$CACHE" ]; then
    echo "downloading zlib 1.4"
    curl -fL --retry 3 -o "$CACHE" "$URL"
fi
echo "$SHA256  $CACHE" | sha256sum -c -

TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT
tar -xzf "$CACHE" -C "$TMP"
SRC="$TMP/zlib-1.4"
mkdir -p "$DEST"
for f in adler32.c crc32.c inflate.c inffast.c inftrees.c zutil.c \
         deflate.c trees.c compress.c; do
    cp "$SRC/$f" "$DEST/"
done
cp "$SRC"/*.h "$DEST/"
cp "$SRC/LICENSE" "$SRC/README" "$DEST/"
echo "updated $DEST"
