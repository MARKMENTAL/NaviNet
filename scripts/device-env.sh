#!/bin/sh
# Load Miyoo Mini Plus SSH credentials for deploy/run/shot scripts.
# Credentials come from the gitignored env/miyoo-creds.md (or MIYOO_CREDS_FILE),
# with MIYOO_HOST / MIYOO_PASS environment variables taking precedence.

if [ -z "${ROOT:-}" ]; then
    ROOT=$(CDPATH= cd -- "$(dirname "$0")/.." && pwd)
fi
CREDS=${MIYOO_CREDS_FILE:-"$ROOT/env/miyoo-creds.md"}

if [ -f "$CREDS" ]; then
    _miyoo_env_host=${MIYOO_HOST-}
    _miyoo_env_pass=${MIYOO_PASS-}
    # The file uses shell-compatible KEY='value' lines; Markdown headings are comments.
    # shellcheck disable=SC1090
    . "$CREDS"
    if [ -n "$_miyoo_env_host" ]; then
        MIYOO_HOST=$_miyoo_env_host
    fi
    if [ -n "$_miyoo_env_pass" ]; then
        MIYOO_PASS=$_miyoo_env_pass
    fi
    unset _miyoo_env_host _miyoo_env_pass
fi

if [ -z "${MIYOO_HOST:-}" ] || [ -z "${MIYOO_PASS:-}" ]; then
    echo "Missing Miyoo credentials." >&2
    echo "Create env/miyoo-creds.md from env/miyoo-creds.example.md, or export MIYOO_HOST and MIYOO_PASS." >&2
    exit 1
fi

HOST=$MIYOO_HOST
PASS=$MIYOO_PASS
