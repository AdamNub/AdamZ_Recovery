#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_ROOT="$(cd -- "${SCRIPT_DIR}/.." && pwd)"
WORKSPACE="${1:-${HOME}/AdamzRecovery-source}"
MANIFEST_URL="https://github.com/minimal-manifest-twrp/platform_manifest_twrp_aosp.git"
MANIFEST_COMMIT="6dc117d9cbd08430daa16db2013560e1c4017fa8"
LOCAL_MANIFEST="${PROJECT_ROOT}/manifests/adamz-nashc.xml"

if ! command -v repo >/dev/null 2>&1; then
    echo "ERROR: Android repo launcher is not installed or in PATH." >&2
    exit 1
fi

if ! command -v git >/dev/null 2>&1; then
    echo "ERROR: git is not installed or not in PATH." >&2
    exit 1
fi

if [[ ! -f "${LOCAL_MANIFEST}" ]]; then
    echo "ERROR: Adamz local manifest not found: ${LOCAL_MANIFEST}" >&2
    exit 1
fi

if [[ -e "${WORKSPACE}/.repo" ]]; then
    echo "ERROR: ${WORKSPACE} already contains a .repo directory." >&2
    echo "Use a new, clean workspace or manually review the existing checkout." >&2
    exit 1
fi

mkdir -p "${WORKSPACE}"
cd "${WORKSPACE}"

echo "Initializing pinned TWRP manifest commit: ${MANIFEST_COMMIT}"
repo init -u "${MANIFEST_URL}" -b "${MANIFEST_COMMIT}"

mkdir -p .repo/local_manifests
install -m 0644 "${LOCAL_MANIFEST}" .repo/local_manifests/adamz-nashc.xml

echo "Synchronizing TWRP source and pinned Adamz reference projects..."
repo sync -c --no-clone-bundle --no-tags --optimized-fetch --prune -j"${REPO_JOBS:-4}"

echo "Staging the universal Adamz platform into the Android source tree..."
bash "${SCRIPT_DIR}/stage-adamz-platform.sh" "${WORKSPACE}"

echo "Staging the conservative nashc TWRP device tree and pinned kernel source..."
bash "${SCRIPT_DIR}/stage-nashc-device-tree.sh" "${WORKSPACE}"

echo "Capturing immutable revisions for every synchronized project..."
python3 "${SCRIPT_DIR}/capture-resolved-source.py" "${WORKSPACE}"

echo
echo "Verifying the synchronized universal recovery source workspace..."
bash "${SCRIPT_DIR}/verify-recovery-source.sh" "${WORKSPACE}"

echo
echo "Source synchronization, platform staging, nashc device staging, and workspace verification completed."
echo "Workspace: ${WORKSPACE}"
echo "NOTE: Device integration, Android compilation, image packaging, and hardware validation remain separate gates."
