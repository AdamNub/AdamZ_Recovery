#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
TMP_BASE="${TMPDIR:-/tmp}"
WORKDIR="$(mktemp -d "$TMP_BASE/adamz-build-scripts-XXXXXX")"
trap 'rm -rf "$WORKDIR"' EXIT

echo "Testing check-build-env.sh --help..."
bash "$ROOT_DIR/scripts/check-build-env.sh" --help >/dev/null

echo "Testing build-platform.sh --dry-run (host)..."
DRY_HOST="$(bash "$ROOT_DIR/scripts/build-platform.sh" --mode host --dry-run --werror)"
grep -q 'ADAMZ_ENABLE_WERROR=ON' <<<"$DRY_HOST"
grep -q 'verify-build-artifacts.sh' <<<"$DRY_HOST"

echo "Testing build-platform.sh --dry-run (android-modules)..."
DRY_ANDROID="$(bash "$ROOT_DIR/scripts/build-platform.sh" --mode android-modules --android-top "$WORKDIR" --dry-run)"
grep -q 'libadamz_twrp_ui' <<<"$DRY_ANDROID"

echo "Testing verify-build-artifacts.sh (android-image)..."
VALID_IMG="$WORKDIR/recovery.img"
BAD_MAGIC="$WORKDIR/bad_magic.img"
TOO_BIG="$WORKDIR/too_big.img"
python3 -c '
import sys
open(sys.argv[1], "wb").write(b"ANDROID!" + b"\x00" * 64)
open(sys.argv[2], "wb").write(b"NOTABoot" + b"\x00" * 64)
open(sys.argv[3], "wb").write(b"ANDROID!" + b"\x00" * 200)
' "$VALID_IMG" "$BAD_MAGIC" "$TOO_BIG"

bash "$ROOT_DIR/scripts/verify-build-artifacts.sh" \
    --mode android-image --image "$VALID_IMG" --max-bytes 128 \
    --manifest "$WORKDIR/img.sha256" >/dev/null
test -s "$WORKDIR/img.sha256"

if bash "$ROOT_DIR/scripts/verify-build-artifacts.sh" --mode android-image --image "$BAD_MAGIC" --max-bytes 128 >/dev/null 2>&1; then
    echo "FAIL: bad magic image should have been rejected" >&2
    exit 1
fi
if bash "$ROOT_DIR/scripts/verify-build-artifacts.sh" --mode android-image --image "$TOO_BIG" --max-bytes 128 >/dev/null 2>&1; then
    echo "FAIL: oversized image should have been rejected" >&2
    exit 1
fi

echo "Testing verify-build-artifacts.sh (host mock artifacts)..."
MOCK_BUILD="$WORKDIR/mock-build"
mkdir -p "$MOCK_BUILD"
printf 'fake-archive' > "$MOCK_BUILD/libadamz_core.a"
while read -r name; do
    printf '#!/usr/bin/env bash\nexit 0\n' > "$MOCK_BUILD/$name"
    chmod +x "$MOCK_BUILD/$name"
done < <(
    grep -oE 'add_executable\((adamz_[A-Za-z0-9_]+)' "$ROOT_DIR/platform/adamz/core/CMakeLists.txt" \
        | sed 's/^add_executable(//' \
        | grep -v '^adamz_liblp_decoder_fuzzer$' \
        | sort -u
)
bash "$ROOT_DIR/scripts/verify-build-artifacts.sh" \
    --mode host --build-dir "$MOCK_BUILD" --manifest "$WORKDIR/host.sha256" >/dev/null
test -s "$WORKDIR/host.sha256"

# Missing a test binary must fail.
rm -f "$MOCK_BUILD/adamz_core_tests"
if bash "$ROOT_DIR/scripts/verify-build-artifacts.sh" --mode host --build-dir "$MOCK_BUILD" >/dev/null 2>&1; then
    echo "FAIL: missing host test binary should have failed validation" >&2
    exit 1
fi

echo "Testing verify-build-artifacts.sh (android-soong mock)..."
SOONG_OUT="$WORKDIR/soong"
mkdir -p "$SOONG_OUT"
for f in libadamz_core.a libadamz_twrp_ui.a libguitwrp.a adamz_core_tests; do
    printf 'ok' > "$SOONG_OUT/$f"
done
bash "$ROOT_DIR/scripts/verify-build-artifacts.sh" --mode android-soong --out-dir "$SOONG_OUT" >/dev/null

echo "All build script tests passed"
