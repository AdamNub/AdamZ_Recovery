#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_ROOT="$(cd -- "${SCRIPT_DIR}/.." && pwd)"
STAGER="${SCRIPT_DIR}/stage-adamz-platform.sh"
VERIFIER="${SCRIPT_DIR}/verify-recovery-source.sh"
TEMP_ROOT="$(mktemp -d)"
trap 'rm -rf "${TEMP_ROOT}"' EXIT

WORKSPACE="${TEMP_ROOT}/android workspace"
mkdir -p "${WORKSPACE}/.repo" "${WORKSPACE}/build/make/core" "${WORKSPACE}/build/soong" "${WORKSPACE}/bootable/recovery" "${WORKSPACE}/vendor/twrp"
: > "${WORKSPACE}/.repo/manifest.xml"
: > "${WORKSPACE}/build/make/core/envsetup.mk"
: > "${WORKSPACE}/build/soong/Android.bp"
: > "${WORKSPACE}/bootable/recovery/Android.bp"
: > "${WORKSPACE}/vendor/twrp/Android.mk"
printf '%s\n' 'build/make : platform/build' 'build/soong : platform/build/soong' 'bootable/recovery : TeamWin/android_bootable_recovery' 'vendor/twrp : TeamWin/android_vendor_twrp' > "${TEMP_ROOT}/repo-list"
mkdir -p "${TEMP_ROOT}/bin"
cat > "${TEMP_ROOT}/bin/repo" <<'REPO'
#!/usr/bin/env bash
set -euo pipefail
[[ "$1" == "list" ]] || exit 2
cat "${ADAMZ_TEST_REPO_LIST}"
REPO
chmod +x "${TEMP_ROOT}/bin/repo"
export ADAMZ_TEST_REPO_LIST="${TEMP_ROOT}/repo-list"
export PATH="${TEMP_ROOT}/bin:${PATH}"

bash "${STAGER}" "${WORKSPACE}"
bash "${VERIFIER}" "${WORKSPACE}"

if bash "${STAGER}" "${WORKSPACE}" >/dev/null 2>&1; then
    echo "ERROR: staging unexpectedly overwrote an existing platform tree." >&2
    exit 1
fi

MISSING_WORKSPACE="${TEMP_ROOT}/missing-project"
cp -a "${WORKSPACE}" "${MISSING_WORKSPACE}"
rm -rf "${MISSING_WORKSPACE}/vendor/twrp"
if bash "${VERIFIER}" "${MISSING_WORKSPACE}" >/dev/null 2>&1; then
    echo "ERROR: verifier accepted a workspace missing vendor/twrp." >&2
    exit 1
fi

echo "Adamz recovery source workspace tests: PASS"
