# Realme 8 4G — Device Profile

**Profile ID:** `realme/nashc`  
**Profile schema:** 1 (proposed)  
**Profile revision:** 1 (source-audit draft)  
**Compatibility status:** Detection/source-audit only; not certified

## 1. Identity

| Field | Value | Evidence status |
|---|---|---|
| Manufacturer | realme | Device product makefile |
| Model | RMX3085 | Device product makefile |
| Codename | nashc | Device tree path and product |
| Accepted OTA aliases | RMX3085L1, RMX3085, nashc | Device BoardConfig assertion |
| Platform | MT6785 / RM6785 | Device BoardConfig and kernel config |
| CPU architecture | arm64 | Device BoardConfig |
| CPU variant | cortex-a55 | Device BoardConfig |
| Display dimensions | 1080 × 2400 | Device product configuration |
| Declared screen density | 440 dpi | Device BoardConfig |

Identity aliases are hints for matching, not sufficient authorization for destructive actions.

## 2. Boot and kernel declarations

The existing device BoardConfig declares:
- Boot header version 2.
- Kernel image name `Image.gz`.
- DTB included in boot image.
- Separate DTBO handling.
- 2048-byte kernel page size.
- LZ4 ramdisk compression.
- Recovery partition image size declaration of 134217728 bytes.
- Kernel source path `kernel/realme/nashc`.
- Kernel defconfig `nashc_defconfig`.

The exact boot image layout, recovery partition availability, bootloader behavior, and compatibility of these declarations with the selected TWRP baseline must be tested before building a flashable image.

## 3. Partition architecture declarations

The current ROM configuration declares:
- A non-A/B OTA configuration (`AB_OTA_UPDATER := false`).
- Dynamic partitions enabled.
- Logical partitions `system`, `system_ext`, `vendor`, `product`, and `odm` in the declared `main` group.
- A super partition declaration.
- `userdata` as F2FS in the fstab.
- `cache` and `metadata` as ext4 in the fstab.
- `boot`, `recovery`, and `dtbo` entries in the fstab.

These are source-tree declarations, not a complete verified physical partition map. The final recovery profile must be generated from corroborated device-specific sources and runtime observations.

## 4. Encryption

The fstab declares F2FS userdata with inline-crypt and file-encryption options, and references metadata key storage. This indicates an encryption-related configuration, but does not prove that the recovery environment can decrypt the installed data.

Until the exact encryption scheme, required Trustonic/TEE dependencies, key handling, metadata access, and successful decryption tests are established, Adamz must report data decryption as unknown/unsupported and must not offer a misleading decrypt action.

## 5. Profile state

This profile is a source-audit draft. It must not be used as a production flashing profile. Update its revision and support state only after collecting runtime partition evidence and completing the device validation matrix.
