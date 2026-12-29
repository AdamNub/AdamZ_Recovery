#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd -- "$(dirname -- "\${BASH_SOURCE[0]}")" && pwd)"
PROJECT_ROOT="$(cd -- "\${SCRIPT_DIR}/.." && pwd)"
WORKSPACE="\${1:?Usage: stage-nashc-device-tree.sh WORKSPACE}"
DEVICE_SOURCE="\${PROJECT_ROOT}/devices/realme/nashc/twrp"
KERNEL_REFERENCE="\${WORKSPACE}/reference/kernel/realme/nashc-rr17"
DEVICE_DESTINATION="\${WORKSPACE}/device/realme/nashc"
KERNEL_DESTINATION="\${WORKSPACE}/kernel/realme/nashc"
EXPECTED_KERNEL_REVISION="\${ADAMZ_EXPECTED_KERNEL_REVISION:-713544244e37806e9599ab24773c007b3fefc156}"

for command_name in git tar; do
    if ! command -v "\${command_name}" >/dev/null 2>&1; then
        echo "ERROR: Required command not found: \${command_name}" >&2
        exit 1
    fi
done

if [[ ! -d "\${DEVICE_SOURCE}" ]]; then
    echo "ERROR: nashc TWRP device source is missing: \${DEVICE_SOURCE}" >&2
    exit 1
fi
if [[ ! -d "\${KERNEL_REFERENCE}" ]]; then
    echo "ERROR: pinned nashc kernel reference is missing: \${KERNEL_REFERENCE}" >&2
    exit 1
fi
if [[ -e "\${DEVICE_DESTINATION}" || -L "\${DEVICE_DESTINATION}" ]]; then
    echo "ERROR: refusing to overwrite existing device tree: \${DEVICE_DESTINATION}" >&2
    exit 1
fi
if [[ -e "\${KERNEL_DESTINATION}" || -L "\${KERNEL_DESTINATION}" ]]; then
    echo "ERROR: refusing to overwrite existing kernel tree: \${KERNEL_DESTINATION}" >&2
    exit 1
fi

kernel_revision="$(git -C "\${KERNEL_REFERENCE}" rev-parse HEAD)"
if [[ "\${kernel_revision}" != "\${EXPECTED_KERNEL_REVISION}" ]]; then
    echo "ERROR: nashc kernel revision mismatch." >&2
    echo "Expected: \${EXPECTED_KERNEL_REVISION}" >&2
    echo "Actual:   \${kernel_revision}" >&2
    exit 1
fi

test -s "\${KERNEL_REFERENCE}/Makefile"
test -s "\${KERNEL_REFERENCE}/arch/arm64/configs/nashc_defconfig"
test -s "\${DEVICE_SOURCE}/BoardConfig.mk"
test -s "\${DEVICE_SOURCE}/AndroidProducts.mk"
test -s "\${DEVICE_SOURCE}/twrp_nashc.mk"
test -s "\${DEVICE_SOURCE}/recovery.fstab"

echo "Staging the audited nashc TWRP device configuration..."
mkdir -p "$(dirname -- "\${DEVICE_DESTINATION}")"
cp -a "\${DEVICE_SOURCE}" "\${DEVICE_DESTINATION}"

echo "Copying the pinned nashc kernel source without repository metadata..."
mkdir -p "$(dirname -- "\${KERNEL_DESTINATION}")"
mkdir "\${KERNEL_DESTINATION}"
tar --exclude=.git -cf - -C "\${KERNEL_REFERENCE}" . | tar -xf - -C "\${KERNEL_DESTINATION}"

test -s "\${KERNEL_DESTINATION}/Makefile"
test -s "\${KERNEL_DESTINATION}/arch/arm64/configs/nashc_defconfig"
if [[ -e "\${KERNEL_DESTINATION}/.git" ]]; then
    echo "ERROR: kernel staging unexpectedly copied repository metadata." >&2
    exit 1
fi

bootstrap_revision="$(git -C "\${PROJECT_ROOT}" rev-parse HEAD 2>/dev/null || echo unavailable)"
cat > "\${WORKSPACE}/.adamz-nashc-device-source-revision" <<EOF
device_source=AdamNub/AdamZ_Recovery:devices/realme/nashc/twrp
bootstrap_revision=\${bootstrap_revision}
kernel_source=AdamNub/android_kernel_realme_nashc
kernel_reference_path=reference/kernel/realme/nashc-rr17
kernel_revision=\${kernel_revision}
device_destination=device/realme/nashc
kernel_destination=kernel/realme/nashc
EOF

echo "nashc device and kernel staging: PASS"
echo "Device tree: \${DEVICE_DESTINATION}"
echo "Kernel tree: \${KERNEL_DESTINATION}"
echo "Kernel revision: \${kernel_revision}"
