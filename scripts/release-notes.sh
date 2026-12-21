#!/usr/bin/env bash
# RNT1: Generate release notes and verifiable SHA-256 checksums for a NaviNet zip.
set -euo pipefail

ROOT=$(CDPATH= cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
DIST_DIR="$ROOT/dist"
VERSION=""
ZIP_PATH=""
SINCE=""

usage() {
    cat <<'USAGE'
Usage: scripts/release-notes.sh [options]

Generate dist/NaviNet-v<VERSION>.md and
dist/NaviNet-v<VERSION>-SHA256SUMS.txt for a release zip.

Options:
  --version VERSION   Release version (default: VERSION from Makefile)
  --zip PATH          Release zip path (default: dist/NaviNet-<VERSION>.zip)
  --since REF         Changelog baseline ref (default: latest prior v* tag)
  -h, --help          Show this help

Outputs are written alongside the release zip.
USAGE
}

die() {
    printf 'release-notes: %s\n' "$*" >&2
    exit 1
}

while [ "$#" -gt 0 ]; do
    case "$1" in
        --version)
            [ "$#" -ge 2 ] || die "--version requires a value"
            VERSION=$2
            shift 2
            ;;
        --version=*)
            VERSION=${1#*=}
            shift
            ;;
        --zip)
            [ "$#" -ge 2 ] || die "--zip requires a path"
            ZIP_PATH=$2
            shift 2
            ;;
        --zip=*)
            ZIP_PATH=${1#*=}
            shift
            ;;
        --since)
            [ "$#" -ge 2 ] || die "--since requires a value"
            SINCE=$2
            shift 2
            ;;
        --since=*)
            SINCE=${1#*=}
            shift
            ;;
        -h|--help)
            usage
            exit 0
            ;;
        *)
            usage >&2
            die "unknown option: $1"
            ;;
    esac
done

for cmd in awk git mktemp unzip sha256sum stat date; do
    command -v "$cmd" >/dev/null 2>&1 || die "required command not found: $cmd"
done

if [ -z "$VERSION" ]; then
    VERSION=$(awk '
        /^VERSION[[:space:]]*:=/ {
            sub(/^[^:]*:=/, "")
            gsub(/^[[:space:]]+|[[:space:]]+$/, "")
            print
            exit
        }
    ' "$ROOT/Makefile")
fi
VERSION=${VERSION#v}
[ -n "$VERSION" ] || die "could not determine version from Makefile or --version"
[[ "$VERSION" =~ ^[0-9A-Za-z][0-9A-Za-z._+-]*$ ]] || die "invalid version: $VERSION"
TAG="v$VERSION"

if [ -n "$ZIP_PATH" ]; then
    if [[ "$ZIP_PATH" != /* ]]; then
        ZIP_PATH="$PWD/$ZIP_PATH"
    fi
    [ -f "$ZIP_PATH" ] || die "release zip not found: $ZIP_PATH"
    ZIP_DIR=$(CDPATH= cd -- "$(dirname -- "$ZIP_PATH")" && pwd)
    ZIP_PATH="$ZIP_DIR/$(basename -- "$ZIP_PATH")"
    DIST_DIR="$ZIP_DIR"
else
    ZIP_PATH="$DIST_DIR/NaviNet-${VERSION}.zip"
    [ -f "$ZIP_PATH" ] || die "release zip not found: $ZIP_PATH (run make dist first)"
fi

ZIP_NAME=$(basename -- "$ZIP_PATH")
NOTES_NAME="NaviNet-v${VERSION}.md"
SUMS_NAME="NaviNet-v${VERSION}-SHA256SUMS.txt"
NOTES_PATH="$DIST_DIR/$NOTES_NAME"
SUMS_PATH="$DIST_DIR/$SUMS_NAME"

BASELINE_REF=""
if [ -n "$SINCE" ]; then
    if ! git -C "$ROOT" rev-parse --verify --quiet "${SINCE}^{commit}" >/dev/null; then
        die "changelog baseline ref not found: $SINCE"
    fi
    BASELINE_REF=$SINCE
else
    while IFS= read -r tag; do
        [ -n "$tag" ] || continue
        [ "$tag" = "$TAG" ] && continue
        if git -C "$ROOT" merge-base --is-ancestor "$tag" HEAD 2>/dev/null; then
            BASELINE_REF=$tag
            break
        fi
    done < <(git -C "$ROOT" tag --list 'v*' --sort=-version:refname)
fi

CHANGELOG_FILE=""
cleanup() {
    if [ -n "$CHANGELOG_FILE" ]; then
        rm -f "$CHANGELOG_FILE"
    fi
}
trap cleanup EXIT
if [ -n "$BASELINE_REF" ]; then
    CHANGELOG_FILE=$(mktemp)
    while IFS=$'\t' read -r hash subject; do
        [ -n "$hash" ] || continue
        case "$subject" in
            "Release "*|"Docs:"*|*": document "*|*": record "*)
                continue
                ;;
        esac
        doc_only=1
        changed=0
        while IFS= read -r path; do
            [ -n "$path" ] || continue
            changed=1
            case "$path" in
                README.md|AGENTS.md|LICENSE|docs/*|app/licenses/*|*.md)
                    ;;
                *)
                    doc_only=0
                    break
                    ;;
            esac
        done < <(git -C "$ROOT" diff-tree --no-commit-id --name-only -r "$hash")
        if [ "$changed" -eq 1 ] && [ "$doc_only" -eq 1 ]; then
            continue
        fi
        printf -- '- %s\n' "$subject" >> "$CHANGELOG_FILE"
    done < <(git -C "$ROOT" log --no-merges --format='%H%x09%s' "${BASELINE_REF}..HEAD")
fi

if ! unzip -tq "$ZIP_PATH" >/dev/null 2>&1; then
    die "zip integrity check failed: $ZIP_PATH"
fi

HASH=$(sha256sum "$ZIP_PATH" | awk '{ print $1; exit }')
[[ "$HASH" =~ ^[0-9a-f]{64}$ ]] || die "failed to compute SHA-256 for $ZIP_PATH"
ZIP_BYTES=$(stat -c '%s' "$ZIP_PATH")
BIN_BYTES=$(unzip -l "$ZIP_PATH" | awk '$4 == "NaviNet/navinet" { print $1; exit }')
if [ -z "$BIN_BYTES" ]; then
    BIN_BYTES="unknown"
fi

BUILD_DATE=$(date -u '+%Y-%m-%d %H:%M UTC')
HOST_OS=""
if [ -r /etc/os-release ]; then
    HOST_OS=$(awk '
        /^PRETTY_NAME=/ {
            sub(/^PRETTY_NAME=/, "")
            gsub(/^"|"$/, "")
            print
            exit
        }
    ' /etc/os-release)
fi
if [ -z "$HOST_OS" ]; then
    HOST_OS=$(uname -s -r)
fi
GLIBC=""
if command -v ldd >/dev/null 2>&1; then
    GLIBC=$(ldd --version 2>/dev/null | awk 'NR == 1 { print; exit }')
fi
if [ -z "$GLIBC" ] && command -v getconf >/dev/null 2>&1; then
    GLIBC=$(getconf GNU_LIBC_VERSION 2>/dev/null || true)
fi
if [ -z "$GLIBC" ]; then
    GLIBC="unknown"
fi

awk -v hash="$HASH" -v name="$ZIP_NAME" '
    BEGIN { printf "%s  %s\n", hash, name }
' > "$SUMS_PATH"

if ! (cd "$DIST_DIR" && sha256sum -c "$SUMS_NAME" >/dev/null 2>&1); then
    die "checksum verification failed for $ZIP_PATH"
fi

awk \
    -v version="$VERSION" \
    -v tag="$TAG" \
    -v zip_name="$ZIP_NAME" \
    -v sums_name="$SUMS_NAME" \
    -v hash="$HASH" \
    -v zip_bytes="$ZIP_BYTES" \
    -v bin_bytes="$BIN_BYTES" \
    -v build_date="$BUILD_DATE" \
    -v host_os="$HOST_OS" \
    -v glibc="$GLIBC" \
    -v readme="$ROOT/README.md" \
    -v changelog="$CHANGELOG_FILE" \
    -v changelog_title="$BASELINE_REF" '
BEGIN {
    in_features = 0
    n_highlights = 0
    n_changes = 0
    while ((getline line < readme) > 0) {
        if (line == "## Features") {
            in_features = 1
            continue
        }
        if (in_features && line ~ /^## /) {
            break
        }
        if (in_features && line ~ /^- \*\*/) {
            rest = line
            sub(/^- \*\*/, "", rest)
            pos = index(rest, "**")
            if (pos > 0) {
                titles[++n_highlights] = substr(rest, 1, pos - 1)
            }
        }
    }
    close(readme)
    if (n_highlights == 0) {
        print "README.md Features section has no bold feature bullets" > "/dev/stderr"
        exit 1
    }
    if (changelog != "") {
        while ((getline line < changelog) > 0) {
            if (line != "") {
                changes[++n_changes] = line
            }
        }
        close(changelog)
    }

    print "# NaviNet " tag
    print ""
    print "## Downloads"
    print ""
    print "- `" zip_name "` — Miyoo Mini Plus / OnionOS (ARMv7)"
    print ""
    print "## SHA-256"
    print ""
    print "```text"
    print hash "  " zip_name
    print "```"
    print ""
    print "Verify from the directory containing the release zip:"
    print ""
    print "```sh"
    print "sha256sum -c " sums_name
    print "```"
    print ""
    print "Expected:"
    print ""
    print "```text"
    print zip_name ": OK"
    print "```"
    print ""
    print "## Requirements"
    print ""
    print "- Miyoo Mini Plus running OnionOS 4.4 or the Red Onion fork (tested on OnionOS 4.4.0 beta and Red Onion 4.6.0)"
    print "- ARMv7 hard-float Linux with glibc 2.28 runtime compatibility"
    print "- 640x480 32bpp framebuffer (`/dev/fb0`) and `/dev/input/event0`"
    print "- About 10 MB free SD card space for the extracted app and data"
    print "- No extra runtime packages; TLS CA bundle, mbedTLS, libjpeg-turbo, spng and zlib are bundled"
    print ""
    print "## Highlights"
    print ""
    for (i = 1; i <= n_highlights; i++) {
        print "- " titles[i]
    }
    if (n_changes > 0) {
        print ""
        print "## Changes since " changelog_title
        print ""
        for (i = 1; i <= n_changes; i++) {
            print changes[i]
        }
    }
    print ""
    print "## Build details"
    print ""
    print "- Release archive: `" zip_name "` (`" zip_bytes "` bytes)"
    print "- Packaged binary: `app/navinet` (`" bin_bytes "` bytes, stripped)"
    print "- Build date: `" build_date "`"
    print "- Build host: `" host_os "`"
    print "- Host glibc: `" glibc "`"
    print "- Target runtime: ARMv7 hard-float, glibc 2.28 compatible"
    print "- Archive integrity: `unzip -t` passed"
    print "- Checksum verification: `sha256sum -c` passed"
    print ""
    print "## Release checklist"
    print ""
    print "- Tag: `" tag "`"
    print "- Release title: `NaviNet " tag "`"
}
' > "$NOTES_PATH"

printf 'Generated: %s\n' "$NOTES_PATH"
printf 'Generated: %s\n' "$SUMS_PATH"
printf 'Verified: %s: OK\n' "$ZIP_NAME"
