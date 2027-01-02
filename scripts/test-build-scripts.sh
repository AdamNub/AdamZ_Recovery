#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
TMP_BASE="${TMPDIR:-/tmp}"
WORKDIR="$(mktemp -d "$TMP_BASE/adamz-build-scripts-XXXXXX")"
trap 'rm -rf "$WORKDIR"' EXIT

echo "Testing check-build-env.sh --help..."
bash "$ROOT_DIR/scripts/check-build-env.sh" --help >/dev/null

echo "Testing list-soong-modules.py discovery across all Android.bp files..."
SOONG_SUMMARY="$(python3 "$ROOT_DIR/scripts/list-soong-modules.py" \
    --root "$ROOT_DIR/platform/adamz" \
    --format summary \
    --require libadamz_core \
    --require libadamz_rom_diagnostics_core \
    --require libadamz_twrp_ui \
    --require adamz-rom-diagnostics)"
grep -q 'device-framework/Android.bp' <<<"$SOONG_SUMMARY"
grep -q 'storage/Android.bp' <<<"$SOONG_SUMMARY"
grep -q 'across 3 Android.bp file(s)' <<<"$SOONG_SUMMARY"

mapfile -t SOONG_TESTS < <(python3 "$ROOT_DIR/scripts/list-soong-modules.py" --root "$ROOT_DIR/platform/adamz" --kind tests)
test "${#SOONG_TESTS[@]}" -ge 133
grep -qx 'adamz_device_inspection_recovery_tests' <<<"$(printf '%s\n' "${SOONG_TESTS[@]}")"
grep -qx 'adamz_filesystem_management_service_recovery_tests' <<<"$(printf '%s\n' "${SOONG_TESTS[@]}")"
grep -qx 'adamz_rom_diagnostics_capture_tests' <<<"$(printf '%s\n' "${SOONG_TESTS[@]}")"

echo "Testing list-soong-modules.py duplicate and syntax error reporting..."
BAD_BP_DIR="$WORKDIR/bad-bp"
mkdir -p "$BAD_BP_DIR/a" "$BAD_BP_DIR/b"
cat > "$BAD_BP_DIR/a/Android.bp" <<'EOF'
cc_test {
    name: "adamz_dup_tests",
}
EOF
cat > "$BAD_BP_DIR/b/Android.bp" <<'EOF'
cc_test {
    name: "adamz_dup_tests",
}
EOF
set +e
DUP_ERR="$(python3 "$ROOT_DIR/scripts/list-soong-modules.py" --root "$BAD_BP_DIR" 2>&1)"
DUP_RC=$?
set -e
test "$DUP_RC" -ne 0
grep -q 'duplicate Soong module' <<<"$DUP_ERR"

rm -f "$BAD_BP_DIR/b/Android.bp"
cat > "$BAD_BP_DIR/a/Android.bp" <<'EOF'
cc_test {
    name: "adamz_unclosed_tests",
EOF
set +e
BRACE_ERR="$(python3 "$ROOT_DIR/scripts/list-soong-modules.py" --root "$BAD_BP_DIR" 2>&1)"
BRACE_RC=$?
set -e
test "$BRACE_RC" -ne 0
grep -q 'unclosed brace' <<<"$BRACE_ERR"

echo "Testing build-platform.sh --dry-run (host)..."
DRY_HOST="$(bash "$ROOT_DIR/scripts/build-platform.sh" --mode host --dry-run --werror)"
grep -q 'ADAMZ_ENABLE_WERROR=ON' <<<"$DRY_HOST"
grep -q 'verify-build-artifacts.sh' <<<"$DRY_HOST"

echo "Testing build-platform.sh --dry-run (android-modules)..."
DRY_ANDROID="$(bash "$ROOT_DIR/scripts/build-platform.sh" --mode android-modules --android-top "$WORKDIR" --dry-run)"
grep -q 'libadamz_twrp_ui' <<<"$DRY_ANDROID"
grep -q 'libadamz_rom_diagnostics_core' <<<"$DRY_ANDROID"
grep -q 'adamz-rom-diagnostics' <<<"$DRY_ANDROID"
grep -q 'device-framework/Android.bp' <<<"$DRY_ANDROID"
grep -q 'storage/Android.bp' <<<"$DRY_ANDROID"
grep -q "${#SOONG_TESTS[@]} cc_test modules" <<<"$DRY_ANDROID"

echo "Testing build-platform.sh failure reporting and summary..."
FAKE_BIN="$WORKDIR/fake-bin"
mkdir -p "$FAKE_BIN"
cat > "$FAKE_BIN/cmake" <<'EOF'
#!/usr/bin/env bash
echo "CMake error: simulated configure failure" >&2
exit 42
EOF
chmod +x "$FAKE_BIN/cmake"
FAIL_OUT="$WORKDIR/fail-summary.txt"
set +e
PATH="$FAKE_BIN:$PATH" bash "$ROOT_DIR/scripts/build-platform.sh" \
    --mode host --skip-env-check --build-dir "$WORKDIR/fail-build" \
    --log-dir "$WORKDIR/fail-logs" >"$FAIL_OUT" 2>&1
FAIL_RC=$?
set -e
test "$FAIL_RC" -eq 42
grep -q 'build summary (host): FAIL' "$FAIL_OUT"
grep -q 'Failed stage: cmake-configure (exit code 42)' "$FAIL_OUT"
grep -q 'simulated configure failure' "$FAIL_OUT"
test -s "$WORKDIR/fail-logs/cmake-configure.log"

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

rm -f "$MOCK_BUILD/adamz_core_tests"
if bash "$ROOT_DIR/scripts/verify-build-artifacts.sh" --mode host --build-dir "$MOCK_BUILD" >/dev/null 2>&1; then
    echo "FAIL: missing host test binary should have failed validation" >&2
    exit 1
fi

echo "Testing verify-build-artifacts.sh (android-soong full mock)..."
SOONG_OUT="$WORKDIR/soong"
mkdir -p "$SOONG_OUT"
for f in libadamz_core.a libadamz_rom_diagnostics_core.a libadamz_twrp_ui.a libguitwrp.a adamz-rom-diagnostics; do
    printf 'ok' > "$SOONG_OUT/$f"
done
for t in "${SOONG_TESTS[@]}"; do
    printf 'ok' > "$SOONG_OUT/$t"
done
bash "$ROOT_DIR/scripts/verify-build-artifacts.sh" \
    --mode android-soong --out-dir "$SOONG_OUT" \
    --platform-dir "$ROOT_DIR/platform/adamz" \
    --manifest "$WORKDIR/soong.sha256" >/dev/null
test -s "$WORKDIR/soong.sha256"

# Missing daemon binary must fail and name it.
rm -f "$SOONG_OUT/adamz-rom-diagnostics"
set +e
ERR_DAEMON="$(bash "$ROOT_DIR/scripts/verify-build-artifacts.sh" \
    --mode android-soong --out-dir "$SOONG_OUT" \
    --platform-dir "$ROOT_DIR/platform/adamz" 2>&1)"
DAEMON_RC=$?
set -e
test "$DAEMON_RC" -ne 0
grep -q 'adamz-rom-diagnostics' <<<"$ERR_DAEMON"
printf 'ok' > "$SOONG_OUT/adamz-rom-diagnostics"

# Missing device-framework/Android.bp test must fail and name it.
rm -f "$SOONG_OUT/adamz_device_inspection_recovery_tests"
set +e
ERR_DEV_TEST="$(bash "$ROOT_DIR/scripts/verify-build-artifacts.sh" \
    --mode android-soong --out-dir "$SOONG_OUT" \
    --platform-dir "$ROOT_DIR/platform/adamz" 2>&1)"
DEV_RC=$?
set -e
test "$DEV_RC" -ne 0
grep -q 'adamz_device_inspection_recovery_tests' <<<"$ERR_DEV_TEST"
printf 'ok' > "$SOONG_OUT/adamz_device_inspection_recovery_tests"

# Missing storage/Android.bp test must fail and name it.
rm -f "$SOONG_OUT/adamz_filesystem_management_service_recovery_tests"
set +e
ERR_STOR_TEST="$(bash "$ROOT_DIR/scripts/verify-build-artifacts.sh" \
    --mode android-soong --out-dir "$SOONG_OUT" \
    --platform-dir "$ROOT_DIR/platform/adamz" 2>&1)"
STOR_RC=$?
set -e
test "$STOR_RC" -ne 0
grep -q 'adamz_filesystem_management_service_recovery_tests' <<<"$ERR_STOR_TEST"

echo "All build script tests passed"
