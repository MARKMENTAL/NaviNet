#!/bin/sh
# Run NaviNet on the device over SSH. Press MENU on the handheld to exit.
# MainUI is stopped while the app owns the framebuffer and resumed afterwards.
set -eu

HOST=${MIYOO_HOST:-root@REDACTED_DEVICE_HOST}
PASS=${MIYOO_PASS:-REDACTED_PASSWORD}
REMOTE=${MIYOO_APP_DIR:-/mnt/SDCARD/App/NaviNet}

resume_mainui() {
    sshpass -p "$PASS" ssh -o StrictHostKeyChecking=no "$HOST" \
        "killall -CONT MainUI 2>/dev/null || true" >/dev/null 2>&1 || true
}
trap resume_mainui EXIT INT TERM

sshpass -p "$PASS" ssh -o StrictHostKeyChecking=no "$HOST" \
    "killall -STOP MainUI 2>/dev/null || true; cd '$REMOTE' && ./launch.sh; killall -CONT MainUI 2>/dev/null || true; echo '--- navinet.log (tail) ---'; tail -n 30 data/navinet.log 2>/dev/null"
