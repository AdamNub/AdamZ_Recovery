#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BUILD_TOP="${1:-$PWD}"
RECOVERY="$BUILD_TOP/bootable/recovery"
PATCHES=(
    "$ROOT/ui/adamz/patches/0001-twrp-glass-panel.patch"
    "$ROOT/ui/adamz/patches/0002-adamz-dashboard-theme.patch"
    "$ROOT/ui/adamz/patches/0003-adamz-landscape-dashboard.patch"
    "$ROOT/ui/adamz/patches/0004-adamz-backup-mount-lifecycle.patch"
    "$ROOT/ui/adamz/patches/0005-adamz-backup-startup-reconciliation.patch"
    "$ROOT/ui/adamz/patches/0006-adamz-diagnostics-startup.patch"
    "$ROOT/ui/adamz/patches/0007-adamz-native-action-gate.patch"
    "$ROOT/ui/adamz/patches/0008-adamz-safe-state-variables.patch"
    "$ROOT/ui/adamz/patches/0009-adamz-logs-center.patch"
)
EXPECTED="5c3d206a5eeb3d446bcda8248a405a4b278bab5c"

if [[ ! -e "$RECOVERY/.git" ]]; then
    echo "ERROR: bootable/recovery is not a Git checkout: $RECOVERY" >&2
    exit 1
fi

ACTUAL="$(git -C "$RECOVERY" rev-parse HEAD)"
if [[ "$ACTUAL" != "$EXPECTED" ]]; then
    echo "ERROR: unsupported TWRP base. Expected $EXPECTED, found $ACTUAL" >&2
    exit 1
fi

for PATCH in "${PATCHES[@]}"; do
    if git -C "$RECOVERY" apply --ignore-whitespace --unidiff-zero --reverse --check "$PATCH" >/dev/null 2>&1; then
        echo "Already applied: $(basename "$PATCH")"
        continue
    fi
    git -C "$RECOVERY" apply --ignore-whitespace --unidiff-zero --check "$PATCH"
    git -C "$RECOVERY" apply --ignore-whitespace --unidiff-zero "$PATCH"
    echo "Applied: $(basename "$PATCH")"
done
echo "Applied Adamz TWRP UI, responsive dashboard, lifecycle, and native action security patches."
