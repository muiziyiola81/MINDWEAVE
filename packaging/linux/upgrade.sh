#!/usr/bin/env bash
set -euo pipefail

# Safe Linux upgrade script for MINDWEAVE.
# Preserves /var/lib/mindweave data and /etc/mindweave configuration across package upgrades.

DATA_DIR="${MINDWEAVE_DATA_DIR:-/var/lib/mindweave}"
BACKUP_DIR="${MINDWEAVE_BACKUP_DIR:-/var/backups/mindweave}"
STAMP="$(date -u +%Y%m%dT%H%M%SZ)"

echo "MINDWEAVE Upgrade: checking existing installation..."
if [ -d "${DATA_DIR}" ]; then
    mkdir -p "${BACKUP_DIR}"
    tar -czf "${BACKUP_DIR}/pre-upgrade-${STAMP}.tar.gz" -C "${DATA_DIR}" .
    echo "MINDWEAVE Upgrade: pre-upgrade data backup created at ${BACKUP_DIR}/pre-upgrade-${STAMP}.tar.gz"
fi

if command -v systemctl >/dev/null 2>&1 && systemctl is-active --quiet mindweave.service; then
    systemctl stop mindweave.service
    RESTART_SERVICE=1
else
    RESTART_SERVICE=0
fi

if [ $# -ge 1 ] && [ -f "$1" ]; then
    dpkg -i "$1"
else
    echo "Usage: $0 <mindweave-package.deb>"
    exit 1
fi

if [ "${RESTART_SERVICE}" -eq 1 ]; then
    systemctl start mindweave.service
fi
echo "MINDWEAVE Upgrade complete. Data in ${DATA_DIR} preserved."
