#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_ROOT="$(cd -- "${SCRIPT_DIR}/.." && pwd)"
WORKSPACE="${1:-${HOME}/AdamzRecovery-source}"
SOURCE_DIR="${PROJECT_ROOT}/platform/adamz"
DEST_DIR="${WORKSPACE}/platform/adamz"

if [[ ! -f "${SOURCE_DIR}/Android.bp" || ! -f "${SOURCE_DIR}/core/CMakeLists.txt" ]]; then
    echo "ERROR: Adamz platform sources are incomplete in ${SOURCE_DIR}" >&2
    exit 1
fi

if [[ ! -f "${WORKSPACE}/build/make/core/envsetup.mk" ]]; then
    echo "ERROR: ${WORKSPACE} is not a synchronized Android/TWRP source workspace." >&2
    exit 1
fi

if [[ -e "${DEST_DIR}" ]]; then
    echo "ERROR: refusing to overwrite existing platform tree: ${DEST_DIR}" >&2
    echo "Back it up and remove it explicitly before staging a refreshed copy." >&2
    exit 1
fi

mkdir -p "${WORKSPACE}/platform"
cp -a "${SOURCE_DIR}" "${DEST_DIR}"

if git -C "${PROJECT_ROOT}" rev-parse --verify HEAD >/dev/null 2>&1; then
    git -C "${PROJECT_ROOT}" rev-parse HEAD > "${WORKSPACE}/.adamz-platform-source-revision"
else
    printf '%s\n' "unknown" > "${WORKSPACE}/.adamz-platform-source-revision"
fi

echo "Adamz platform sources staged at: ${DEST_DIR}"
echo "Soong module: libadamz_core (declaration present; Android compilation not yet performed)"
echo "Source revision record: ${WORKSPACE}/.adamz-platform-source-revision"
