#!/bin/sh
# Fetch and unpack the GCC 8.3 / glibc 2.28 toolchain used by OnionOS.
set -eu

ROOT=$(CDPATH= cd -- "$(dirname "$0")/.." && pwd)
DIR="$ROOT/.toolchain"
TC="$DIR/miyoomini-toolchain"
GCC="$TC/usr/bin/arm-linux-gnueabihf-gcc"
URL="https://github.com/shauninman/miyoomini-toolchain-buildroot/releases/download/v0.0.3/miyoomini-toolchain.tar.xz"
SHA256="e158b6ebde0c933ecd57b36760fb8602fad4176a09fb61559dc7bcffe6624f2e"

if [ -x "$GCC" ]; then
    echo "toolchain already present: $TC"
    "$GCC" --version | head -1
    exit 0
fi

mkdir -p "$DIR"
ARCHIVE="$DIR/miyoomini-toolchain.tar.xz"

if [ ! -f "$ARCHIVE" ]; then
    echo "downloading $URL"
    curl -fL --retry 3 -o "$ARCHIVE" "$URL"
fi

if [ -n "$SHA256" ]; then
    echo "$SHA256  $ARCHIVE" | sha256sum -c -
fi

echo "extracting"
tar -xJf "$ARCHIVE" -C "$DIR"
"$GCC" --version | head -1
echo "toolchain ready: $TC"
