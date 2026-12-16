#!/bin/sh
# Run NaviNet on the device over SSH. Press MENU on the handheld to exit.
# MainUI is stopped while the app owns the framebuffer and resumed afterwards.
set -eu

ROOT=$(CDPATH= cd -- "$(dirname "$0")/.." && pwd)
REMOTE=${MIYOO_APP_DIR:-/mnt/SDCARD/App/NaviNet}
. "$ROOT/scripts/device-env.sh"

resume_mainui() {
    sshpass -p "$PASS" ssh -o StrictHostKeyChecking=no "$HOST" \
        "killall -CONT MainUI 2>/dev/null || true" >/dev/null 2>&1 || true
}
trap resume_mainui EXIT INT TERM

sshpass -p "$PASS" ssh -o StrictHostKeyChecking=no "$HOST" \
    "killall -STOP MainUI 2>/dev/null || true; cd '$REMOTE' && ./launch.sh; killall -CONT MainUI 2>/dev/null || true; echo '--- navinet.log (tail) ---'; tail -n 30 data/navinet.log 2>/dev/null"
