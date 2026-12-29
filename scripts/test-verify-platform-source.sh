#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT
WORKSPACE="$TMP/workspace"
BIN="$TMP/bin"
mkdir -p "$BIN" "$WORKSPACE/.repo" \
  "$WORKSPACE/build/make/core" "$WORKSPACE/build/soong" \
  "$WORKSPACE/bootable/recovery" "$WORKSPACE/vendor/twrp/config" \
  "$WORKSPACE/platform/adamz/core"
touch "$WORKSPACE/.repo/manifest.xml" \
  "$WORKSPACE/build/make/core/envsetup.mk" \
  "$WORKSPACE/build/soong/Android.bp" \
  "$WORKSPACE/bootable/recovery/Android.bp" \
  "$WORKSPACE/vendor/twrp/config/common.mk" \
  "$WORKSPACE/platform/adamz/Android.bp" \
  "$WORKSPACE/platform/adamz/core/CMakeLists.txt" \
  "$WORKSPACE/.repo/adamz-resolved-manifest.xml" \
  "$WORKSPACE/.repo/adamz-source-lock.json"
printf '%s\n' "0123456789abcdef0123456789abcdef01234567" > "$WORKSPACE/.adamz-platform-source-revision"
cat > "$BIN/repo" <<'SH'
#!/usr/bin/env bash
if [[ "$1" == "list" ]]; then
  printf '%s\n' \
    'build/make : https://android.googlesource.com/platform/build' \
    'build/soong : https://android.googlesource.com/platform/build/soong' \
    'bootable/recovery : https://github.com/TeamWin/android_bootable_recovery' \
    'vendor/twrp : https://github.com/TeamWin/android_vendor_twrp'
  exit 0
fi
exit 2
SH
chmod +x "$BIN/repo"
PATH="$BIN:$PATH" bash "$ROOT/scripts/verify-platform-source.sh" "$WORKSPACE"
echo "Universal platform source verifier fixture: PASS"
