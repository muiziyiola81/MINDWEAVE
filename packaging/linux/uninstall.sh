#!/usr/bin/env bash
set -euo pipefail

# Safe Linux uninstallation script for MINDWEAVE.
# Preserves organisational data by default unless --purge-data is explicitly passed.

DATA_DIR="${MINDWEAVE_DATA_DIR:-/var/lib/mindweave}"
PURGE_DATA=0
if [ "${1:-}" = "--purge-data" ]; then
    PURGE_DATA=1
fi

if command -v systemctl >/dev/null 2>&1; then
    systemctl stop mindweave.service 2>/dev/null || true
    systemctl disable mindweave.service 2>/dev/null || true
fi

if dpkg -s mindweave >/dev/null 2>&1; then
    apt-get remove -y mindweave || dpkg -r mindweave
fi

if [ "${PURGE_DATA}" -eq 1 ]; then
    if [ -d "${DATA_DIR}" ]; then
        echo "MINDWEAVE Uninstall: --purge-data requested; ensure legal holds are cleared before deleting ${DATA_DIR}"
        rm -rf "${DATA_DIR}"
    fi
else
    echo "MINDWEAVE Uninstall: software removed; organisational data preserved at ${DATA_DIR}"
fi
