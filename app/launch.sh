#!/bin/sh
# OnionOS launcher for NaviNet — a Pocket PC-spirited retro web browser.
#
# Everything NaviNet writes (logs, screenshots, bookmarks, settings) lives
# in ./data so the app folder stays self-contained. OnionOS suspends MainUI
# while an app is running and restores it when this script exits.

APPDIR=$(CDPATH= cd -- "$(dirname "$0")" && pwd)
cd "$APPDIR" || exit 0

export HOME="$APPDIR/data"
mkdir -p "$HOME"
mkdir -p /mnt/SDCARD/NaviNetPages 2>/dev/null || true
LOG="$HOME/navinet.log"

# No core dumps on the SD card.
ulimit -c 0 2>/dev/null

# FAT/exFAT cards may lose the executable bit.
chmod +x "$APPDIR/navinet" 2>/dev/null

# Browse at full speed; Onion restores its governor after the app exits.
GOV=/sys/devices/system/cpu/cpu0/cpufreq/scaling_governor
[ -w "$GOV" ] && echo performance > "$GOV" 2>/dev/null

{
    echo "=== NaviNet started $(date)"
    echo "kernel: $(uname -a)"
    echo "onion:  $(cat /mnt/SDCARD/.tmp_update/onionVersion/version.txt 2>/dev/null)"
    echo "fb0:    $(cat /sys/class/graphics/fb0/virtual_size 2>/dev/null) bpp $(cat /sys/class/graphics/fb0/bits_per_pixel 2>/dev/null) stride $(cat /sys/class/graphics/fb0/stride 2>/dev/null)"
    grep -E 'MemTotal|MemFree|MemAvailable' /proc/meminfo 2>/dev/null
    echo "--- navinet"
} >> "$LOG" 2>&1

"$APPDIR/navinet" "$@" >> "$LOG" 2>&1
STATUS=$?

{
    echo "--- navinet exited with status $STATUS"
    if [ "$STATUS" -gt 128 ]; then
        case $((STATUS - 128)) in
            4)  echo "    SIGILL (illegal instruction)" ;;
            6)  echo "    SIGABRT" ;;
            7)  echo "    SIGBUS" ;;
            9)  echo "    SIGKILL (out of memory?)" ;;
            11) echo "    SIGSEGV" ;;
            15) echo "    SIGTERM" ;;
            *)  echo "    killed by signal $((STATUS - 128))" ;;
        esac
    elif [ "$STATUS" -eq 126 ] || [ "$STATUS" -eq 127 ]; then
        echo "    could not execute navinet (permissions or loader)"
    fi
    dmesg 2>/dev/null | tail -n 12
} >> "$LOG" 2>&1

# Make sure the log reaches the SD card even if the device is switched off.
sync

# Never report a failure code: Onion shows a fatal error dialog for >= 128.
exit 0
