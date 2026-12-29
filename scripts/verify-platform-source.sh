#!/usr/bin/env bash
set -euo pipefail
WORKSPACE="${1:-${HOME}/AdamzRecovery-platform}"
fail() { echo "ERROR: $*" >&2; exit 1; }
[[ -d "${WORKSPACE}/.repo" ]] || fail "missing Repo metadata"
for f in .repo/manifest.xml build/make/core/envsetup.mk build/soong/Android.bp bootable/recovery/Android.bp vendor/twrp/config/common.mk platform/adamz/Android.bp platform/adamz/core/CMakeLists.txt .adamz-platform-source-revision .repo/adamz-resolved-manifest.xml .repo/adamz-source-lock.json; do
  [[ -f "${WORKSPACE}/${f}" ]] || fail "missing required universal source file: ${f}"
done
REVISION="$(cat "${WORKSPACE}/.adamz-platform-source-revision")"
[[ "${REVISION}" =~ ^[0-9a-f]{40}$ ]] || fail "invalid Adamz platform source revision"
command -v repo >/dev/null 2>&1 || fail "repo launcher is required"
PROJECTS="$(cd "${WORKSPACE}" && repo list 2>/dev/null)" || fail "repo list failed"
for p in build/make build/soong bootable/recovery vendor/twrp; do
  grep -Eq "^${p} : " <<< "${PROJECTS}" || fail "required project not registered: ${p}"
done
if grep -Eq '^device/|^kernel/' "${WORKSPACE}/.repo/adamz-resolved-manifest.xml"; then
  echo "NOTE: upstream manifest may include generic device/kernel projects; no Adamz device overlay is allowed here."
fi
echo "Universal Adamz/TWRP source workspace: PASS"
echo "Adamz platform revision: ${REVISION}"
echo "No Adamz device tree or device kernel is part of this bootstrap."
