#!/bin/sh
# Deploy, run NaviNet in autoshot mode, and pull the PPM/PNG screenshot.
# Set NAVINET_URL to load a URL instead of the built-in demo page.
set -eu

ROOT=$(CDPATH= cd -- "$(dirname "$0")/.." && pwd)
HOST=${MIYOO_HOST:-root@REDACTED_DEVICE_HOST}
PASS=${MIYOO_PASS:-REDACTED_PASSWORD}
REMOTE=${MIYOO_APP_DIR:-/mnt/SDCARD/App/NaviNet}
OUT="$ROOT/build/shot"

mkdir -p "$OUT"

URL_CMD=""
if [ -n "${NAVINET_URL:-}" ]; then
    ESCAPED=$(printf "%s" "$NAVINET_URL" | sed "s/'/'\\\\''/g")
    URL_CMD="NAVINET_URL='$ESCAPED'"
fi

resume_mainui() {
    sshpass -p "$PASS" ssh -o StrictHostKeyChecking=no "$HOST" \
        "killall -CONT MainUI 2>/dev/null || true" >/dev/null 2>&1 || true
}
trap resume_mainui EXIT INT TERM

sshpass -p "$PASS" ssh -o StrictHostKeyChecking=no "$HOST" \
    "killall -STOP MainUI 2>/dev/null || true; cd '$REMOTE' && mkdir -p data && rm -f data/shot.ppm && $URL_CMD NAVINET_AUTOSHOT=1 NAVINET_SHOT='$REMOTE/data/shot.ppm' ./navinet; status=\$?; killall -CONT MainUI 2>/dev/null || true; echo autoshot-exit=\$status"

sshpass -p "$PASS" scp -o StrictHostKeyChecking=no "$HOST:$REMOTE/data/shot.ppm" "$OUT/shot.ppm"
if command -v magick >/dev/null 2>&1; then
    magick "$OUT/shot.ppm" "$OUT/shot.png"
elif command -v convert >/dev/null 2>&1; then
    convert "$OUT/shot.ppm" "$OUT/shot.png"
fi
ls -l "$OUT"/shot.ppm "$OUT"/shot.png 2>/dev/null || true
