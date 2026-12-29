#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd -- "$(dirname -- "\${BASH_SOURCE[0]}")" && pwd)"
WORKSPACE="$(mktemp -d)"
trap 'rm -rf "\${WORKSPACE}"' EXIT

KERNEL="\${WORKSPACE}/reference/kernel/realme/nashc-rr17"
mkdir -p "\${KERNEL}/arch/arm64/configs"
git -C "\${WORKSPACE}" init -q
git -C "\${WORKSPACE}" config user.name "Adamz CI"
git -C "\${WORKSPACE}" config user.email "adamz-ci@example.invalid"
printf 'obj-m := test.o\n' > "\${KERNEL}/Makefile"
printf 'CONFIG_ARM64=y\n' > "\${KERNEL}/arch/arm64/configs/nashc_defconfig"
printf 'metadata\n' > "\${KERNEL}/.git-marker"
git -C "\${KERNEL}" init -q
git -C "\${KERNEL}" config user.name "Adamz CI"
git -C "\${KERNEL}" config user.email "adamz-ci@example.invalid"
git -C "\${KERNEL}" add Makefile arch/arm64/configs/nashc_defconfig
git -C "\${KERNEL}" commit -qm "test kernel fixture"
revision="$(git -C "\${KERNEL}" rev-parse HEAD)"

ADAMZ_EXPECTED_KERNEL_REVISION="\${revision}" \
    bash "\${SCRIPT_DIR}/stage-nashc-device-tree.sh" "\${WORKSPACE}"

test -s "\${WORKSPACE}/device/realme/nashc/BoardConfig.mk"
test -s "\${WORKSPACE}/device/realme/nashc/recovery.fstab"
test -s "\${WORKSPACE}/kernel/realme/nashc/arch/arm64/configs/nashc_defconfig"
test ! -e "\${WORKSPACE}/kernel/realme/nashc/.git"
grep -q "kernel_revision=\${revision}" "\${WORKSPACE}/.adamz-nashc-device-source-revision"

echo "nashc device staging tests: PASS"
