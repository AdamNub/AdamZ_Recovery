# Realme 8 4G — Partition and Boot Audit

## 1. Source references

Audited from the `rr-17.0` branch of:
- [Device BoardConfig.mk](https://github.com/AdamNub/android_device_realme_nashc/blob/rr-17.0/BoardConfig.mk)
- [Device fstab.mt6785](https://github.com/AdamNub/android_device_realme_nashc/blob/rr-17.0/init/fstab.mt6785)
- [Recovery init rc](https://github.com/AdamNub/android_device_realme_nashc/blob/rr-17.0/init/init.recovery.mt6785.rc)

## 2. BoardConfig partition-size declarations

The current BoardConfig contains these build declarations:

| Item | Declared bytes | Notes |
|---|---:|---|
| Boot image | 33,554,432 | Build configuration |
| Recovery image | 134,217,728 | Build configuration |
| DTBO image | 8,388,608 | Build configuration |
| Cache image | 452,984,832 | Build configuration |
| Super partition | 10,200,547,328 | Build configuration |
| Flash block size | 131,072 | Build configuration |

These values are not a substitute for runtime verification. Do not use them alone to decide whether a target partition can safely accept an image.

## 3. Logical partition declarations

The BoardConfig declares a dynamic partition group named `main` containing:
- `system`
- `system_ext`
- `vendor`
- `product`
- `odm`

The fstab describes logical mounts for these partitions and includes EROFS/ext4 alternatives. Adamz must detect the actual filesystem and logical mapping at runtime and use the correct recovery-side logical partition support.

## 4. Named partitions present in the fstab

The source fstab includes entries for:
- `boot`, `recovery`, `dtbo`
- `vbmeta`, `vbmeta_system`, `vbmeta_vendor`
- `userdata`, `cache`, `metadata`, `misc`
- `nvram`, `nvcfg`, `nvdata`, `proinfo`, `persist`
- Multiple MediaTek firmware and Oplus-specific partitions

The presence of a name in an fstab does not establish that it is safe to erase, format, or write. In particular, calibration, identity, radio, secure-boot, and firmware partitions must be treated as protected.

## 5. Recovery init behavior requiring review

The existing `init.recovery.mt6785.rc` waits for `/dev/block/sda` and `/dev/block/sdb`, then creates aliases for preloader and preloader_backup.

This is legacy device-specific behavior. Adamz must not copy these aliases blindly. Verify the actual UFS enumeration, by-name symlinks, and target mapping on the device. Prefer canonical, verified by-name links and avoid introducing aliases that could cause an incorrect write target.

## 6. Required runtime audit

Before enabling writes:
1. Capture the complete by-name partition map from the target device.
2. Record major/minor numbers, canonical paths, sizes, and device identity.
3. Inspect super metadata and logical partition mappings read-only.
4. Confirm slot behavior and boot/recovery image destinations.
5. Compare runtime results with the source fstab and BoardConfig.
6. Resolve every discrepancy and review the resulting profile.
7. Test destructive operations only on controlled, disposable targets.

Until then, partition write, format, and erase actions must remain unavailable for this profile.
