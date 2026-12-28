# Adamz Recovery — Realme 8 4G (nashc)

**Device:** Realme 8 4G  
**Model:** RMX3085  
**Known product aliases in the current device tree:** RMX3085L1, RMX3085, nashc  
**Platform:** MediaTek MT6785 / RM6785 (Helio G95)  
**Architecture:** ARM64  
**Kernel baseline:** Linux 4.19 family; the maintained nashc kernel work is based on 4.19.325  
**Status:** Reference-device design and source audit. Not yet an Adamz-certified build.

## 1. Purpose

This directory records the first concrete device-porting target for Adamz Recovery. It is the reference implementation used to validate the universal device profile, adapter boundaries, partition safety rules, and test process.

## 2. Existing source evidence

The following existing repositories and branch provide starting evidence, not automatic approval to copy every setting:

- Device tree: [android_device_realme_nashc](https://github.com/AdamNub/android_device_realme_nashc), branch `rr-17.0`
- Vendor tree: [android_vendor_realme_nashc](https://github.com/AdamNub/android_vendor_realme_nashc), branch `rr-17.0`
- Kernel tree: [android_kernel_realme_nashc](https://github.com/AdamNub/android_kernel_realme_nashc), branch `rr-17.0`

Key audited files:
- Device `BoardConfig.mk`
- Device `device.mk`
- Device `rr_nashc.mk`
- Device `init/fstab.mt6785`
- Device `init/init.recovery.mt6785.rc`
- Kernel `arch/arm64/configs/nashc_defconfig`

The device tree declares ARM64, Cortex-A55 CPU variant, MT6785 platform, recovery image support, a non-A/B OTA configuration, dynamic partitions, and an `Image.gz` kernel image. These are source declarations and must be confirmed against the exact recovery build and target hardware.

## 3. Current support status

- Device identity: source-declared; runtime identity validation still required.
- Recovery boot: not yet certified by Adamz.
- Display and touch: hardware support is present in the existing kernel/device source; Adamz recovery validation is pending.
- Partition map: source fstab and BoardConfig are available; runtime mapping and sizes require confirmation.
- Dynamic partitions: declared by the ROM device configuration; recovery-side logical partition handling must be validated.
- Data encryption: fstab contains file-based encryption and inline-crypt flags; successful recovery decryption is not established by those flags alone.
- USB/ADB: kernel/device configuration contains relevant support; recovery runtime tests are pending.
- Backup/restore, package installation, and reboot targets: not yet certified by Adamz.

## 4. Scope discipline

Do not treat a successful Android ROM build as proof of a successful recovery build. Do not copy ROM-only packages, services, overlays, or init behavior into recovery without identifying their purpose and recovery compatibility.

All partition writes remain disabled until the device profile, running block map, recovery fstab, and operation target have been independently checked.
