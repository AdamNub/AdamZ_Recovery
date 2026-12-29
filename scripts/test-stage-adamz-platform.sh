#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_ROOT="$(cd -- "${SCRIPT_DIR}/.." && pwd)"
STAGER="${SCRIPT_DIR}/stage-adamz-platform.sh"
TEMP_ROOT="$(mktemp -d)"
trap 'rm -rf "${TEMP_ROOT}"' EXIT

WORKSPACE="${TEMP_ROOT}/android workspace"
mkdir -p "${WORKSPACE}/build/make/core"
: > "${WORKSPACE}/build/make/core/envsetup.mk"

bash "${STAGER}" "${WORKSPACE}"

if ! diff -qr "${PROJECT_ROOT}/platform/adamz" "${WORKSPACE}/platform/adamz"; then
    echo "ERROR: staged Adamz platform differs from repository source." >&2
    exit 1
fi

EXPECTED_REVISION="$(git -C "${PROJECT_ROOT}" rev-parse HEAD 2>/dev/null || printf '%s' unknown)"
ACTUAL_REVISION="$(cat "${WORKSPACE}/.adamz-platform-source-revision")"
if [[ "${ACTUAL_REVISION}" != "${EXPECTED_REVISION}" ]]; then
    echo "ERROR: staged source revision does not match repository HEAD." >&2
    exit 1
fi

if bash "${STAGER}" "${WORKSPACE}" >/dev/null 2>&1; then
    echo "ERROR: staging unexpectedly overwrote an existing platform tree." >&2
    exit 1
fi

if [[ ! -f "${WORKSPACE}/platform/adamz/Android.bp" ]]; then
    echo "ERROR: existing staged tree was damaged after overwrite refusal." >&2
    exit 1
fi

INVALID_WORKSPACE="${TEMP_ROOT}/not-android"
mkdir -p "${INVALID_WORKSPACE}"
if bash "${STAGER}" "${INVALID_WORKSPACE}" >/dev/null 2>&1; then
    echo "ERROR: staging accepted a directory without Android build sources." >&2
    exit 1
fi

echo "Adamz platform staging tests: PASS"
