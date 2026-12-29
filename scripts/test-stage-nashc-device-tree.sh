#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
WORKSPACE="$(mktemp -d)"
trap 'rm -rf "${WORKSPACE}"' EXIT

KERNEL="${WORKSPACE}/reference/kernel/realme/nashc-rr17"
mkdir -p "${KERNEL}/arch/arm64/configs"
git -C "${WORKSPACE}" init -q
git -C "${WORKSPACE}" config user.name "Adamz CI"
git -C "${WORKSPACE}" config user.email "adamz-ci@example.invalid"
printf 'obj-m := test.o\n' > "${KERNEL}/Makefile"
printf 'CONFIG_ARM64=y\n' > "${KERNEL}/arch/arm64/configs/nashc_defconfig"
printf 'metadata\n' > "${KERNEL}/.git-marker"
git -C "${KERNEL}" init -q
git -C "${KERNEL}" config user.name "Adamz CI"
git -C "${KERNEL}" config user.email "adamz-ci@example.invalid"
git -C "${KERNEL}" add Makefile arch/arm64/configs/nashc_defconfig
git -C "${KERNEL}" commit -qm "test kernel fixture"
revision="$(git -C "${KERNEL}" rev-parse HEAD)"

ADAMZ_EXPECTED_KERNEL_REVISION="${revision}" \
    bash "${SCRIPT_DIR}/stage-nashc-device-tree.sh" "${WORKSPACE}"

test -s "${WORKSPACE}/device/realme/nashc/BoardConfig.mk"
test -s "${WORKSPACE}/device/realme/nashc/recovery.fstab"
test -s "${WORKSPACE}/kernel/realme/nashc/arch/arm64/configs/nashc_defconfig"
test ! -e "${WORKSPACE}/kernel/realme/nashc/.git"
grep -q "kernel_revision=${revision}" "${WORKSPACE}/.adamz-nashc-device-source-revision"

fstab="${WORKSPACE}/device/realme/nashc/recovery.fstab"
board="${WORKSPACE}/device/realme/nashc/BoardConfig.mk"
if grep -E 'userdata|preloader|nvram|protect1|protect2|/dev/block/sd[a-b]|(^|[ ,])rw([, ]|$)|formattable' "$fstab"; then
    echo "FAIL: initial nashc fstab exposes a protected or write-capable target." >&2
    exit 1
fi
grep -q 'TW_INCLUDE_CRYPTO := false' "$board"
grep -q 'TW_INCLUDE_CRYPTO_FBE := false' "$board"
grep -q 'TW_INCLUDE_FASTBOOTD := false' "$board"
if grep -E 'BOARD_KERNEL_SEPARATED_DTBO|BOARD_INCLUDE_RECOVERY_DTBO' "$board"; then
    echo "FAIL: unverified DTBO packaging must remain disabled." >&2
    exit 1
fi

echo "nashc device staging tests: PASS"
