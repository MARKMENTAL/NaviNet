#!/bin/sh
# Copy the packaged app to the Miyoo Mini Plus.
set -eu

ROOT=$(CDPATH= cd -- "$(dirname "$0")/.." && pwd)
APP="$ROOT/app"
HOST=${MIYOO_HOST:-root@REDACTED_DEVICE_HOST}
PASS=${MIYOO_PASS:-REDACTED_PASSWORD}
REMOTE=${MIYOO_APP_DIR:-/mnt/SDCARD/App/NaviNet}

if [ ! -x "$APP/navinet" ]; then
    echo "app/navinet is missing; run 'make package' first" >&2
    exit 1
fi

cd "$APP"
tar -cf - config.json launch.sh icon.png navinet licenses res |
    sshpass -p "$PASS" ssh -o StrictHostKeyChecking=no "$HOST" \
        "mkdir -p '$REMOTE/data' && tar -C '$REMOTE' -xf - && chmod +x '$REMOTE/launch.sh' '$REMOTE/navinet'"
echo "deployed to $HOST:$REMOTE"
