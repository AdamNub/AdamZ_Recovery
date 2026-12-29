#!/usr/bin/env bash
set -euo pipefail

WORKSPACE="${1:-${HOME}/AdamzRecovery-source}"
fail() { echo "ERROR: $*" >&2; exit 1; }
require_file() { [[ -f "$1" ]] || fail "missing required source file: $1"; }
require_dir() { [[ -d "$1" ]] || fail "missing required source project: $1"; }

[[ -d "${WORKSPACE}/.repo" ]] || fail "missing .repo metadata; initialize and sync with repo first"
require_file "${WORKSPACE}/.repo/manifest.xml"
require_file "${WORKSPACE}/build/make/core/envsetup.mk"
require_file "${WORKSPACE}/build/soong/Android.bp"
require_file "${WORKSPACE}/bootable/recovery/Android.bp"
require_dir "${WORKSPACE}/vendor/twrp"
require_file "${WORKSPACE}/platform/adamz/Android.bp"
require_file "${WORKSPACE}/platform/adamz/core/CMakeLists.txt"
require_file "${WORKSPACE}/.adamz-platform-source-revision"

REVISION="$(cat "${WORKSPACE}/.adamz-platform-source-revision")"
[[ "${REVISION}" =~ ^([0-9a-f]{40}|unknown)$ ]] || fail "invalid Adamz platform revision stamp: ${REVISION}"

if ! command -v repo >/dev/null 2>&1; then
    fail "repo launcher is required to verify synchronized project registration"
fi

MANIFEST_PROJECTS="$(repo -C "${WORKSPACE}" list 2>/dev/null)" || fail "repo list failed; source sync is incomplete"
for project in build/make build/soong bootable/recovery vendor/twrp; do
    grep -Eq "^[^:]+ : ${project}$" <<< "${MANIFEST_PROJECTS}" || fail "required project is not registered by repo: ${project}"
done

echo "Adamz recovery source workspace: PASS"
echo "  Android build system: present"
echo "  TWRP recovery engine and vendor configuration: present"
echo "  Adamz platform and source revision stamp: present (${REVISION})"
echo "  Required repo projects: registered"
echo "NOTE: This verifies source presence only; it does not compile Soong or produce a recovery image."
