#!/bin/sh
# Refresh the vendored mbedTLS 3.6.2 library sources (pinned tarball SHA-256).
set -eu

ROOT=$(CDPATH= cd -- "$(dirname "$0")/.." && pwd)
CACHE="$ROOT/.toolchain/mbedtls-3.6.2.tar.bz2"
DEST="$ROOT/third_party/mbedtls"
URL="https://github.com/Mbed-TLS/mbedtls/releases/download/mbedtls-3.6.2/mbedtls-3.6.2.tar.bz2"
SHA256="8b54fb9bcf4d5a7078028e0520acddefb7900b3e66fec7f7175bb5b7d85ccdca"

mkdir -p "$ROOT/.toolchain"
if [ ! -f "$CACHE" ]; then
    echo "downloading mbedTLS 3.6.2"
    curl -fL --retry 3 -o "$CACHE" "$URL"
fi
echo "$SHA256  $CACHE" | sha256sum -c -

TMP=$(mktemp -d)
tar -xjf "$CACHE" -C "$TMP"
mkdir -p "$DEST"
rm -rf "$DEST/library" "$DEST/include"
cp -r "$TMP/mbedtls-3.6.2/library" "$DEST/library"
cp -r "$TMP/mbedtls-3.6.2/include" "$DEST/include"
cp "$TMP/mbedtls-3.6.2/LICENSE" "$DEST/LICENSE"
rm -rf "$TMP"
echo "updated $DEST"
