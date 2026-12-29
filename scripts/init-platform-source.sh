#!/usr/bin/env bash
set -euo pipefail
SCRIPT_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_ROOT="$(cd -- "${SCRIPT_DIR}/.." && pwd)"
WORKSPACE="${1:-${HOME}/AdamzRecovery-platform}"
MANIFEST_URL="https://github.com/minimal-manifest-twrp/platform_manifest_twrp_aosp.git"
MANIFEST_COMMIT="6dc117d9cbd08430daa16db2013560e1c4017fa8"
LOCAL_MANIFEST="${PROJECT_ROOT}/manifests/adamz-platform.xml"

command -v repo >/dev/null 2>&1 || { echo "ERROR: Android repo launcher is required." >&2; exit 1; }
command -v git >/dev/null 2>&1 || { echo "ERROR: git is required." >&2; exit 1; }
[[ -f "${LOCAL_MANIFEST}" ]] || { echo "ERROR: universal local manifest is missing." >&2; exit 1; }
[[ ! -e "${WORKSPACE}/.repo" ]] || { echo "ERROR: workspace already contains .repo; use a clean directory." >&2; exit 1; }

mkdir -p "${WORKSPACE}"
cd "${WORKSPACE}"
repo init -u "${MANIFEST_URL}" -b "${MANIFEST_COMMIT}"
mkdir -p .repo/local_manifests
install -m 0644 "${LOCAL_MANIFEST}" .repo/local_manifests/adamz-platform.xml
python3 "${SCRIPT_DIR}/generate-platform-lock-manifest.py" \
  "${PROJECT_ROOT}/manifests/platform-source-lock.json" \
  .repo/local_manifests/adamz-platform-revisions.xml

echo "Syncing universal Android/TWRP source with immutable project revisions..."
# Soong parses Android.bp files from every synchronized project, not only the
# selected build target. Include the platform/VTS/CTS source groups required by
# the pinned recovery tree so defaults such as vts_proto_fuzzer_default and
# cts_defaults are present during global module-graph generation.
repo sync -c --groups=default,pdk,pdk-cw-fs,pdk-fs,vts --no-clone-bundle --no-tags --optimized-fetch --prune -j"${REPO_JOBS:-4}"

echo "Staging Adamz platform sources..."
bash "${SCRIPT_DIR}/stage-adamz-platform.sh" "${WORKSPACE}"
python3 "${SCRIPT_DIR}/capture-resolved-source.py" "${WORKSPACE}"
bash "${SCRIPT_DIR}/verify-platform-source.sh" "${WORKSPACE}"

echo "Universal platform source workspace: PASS"
echo "Device trees and device kernels were intentionally not staged."
echo "This is a resolved workspace snapshot, not a release-approved lock or built recovery."
