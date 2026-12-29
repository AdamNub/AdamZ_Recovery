# nashc Reference Gap Analysis — RR and AERA

**Target:** Realme 8 4G / RMX3085 / nashc  
**SoC:** MediaTek MT6785 / RM6785 (Helio G95)  
**References reviewed:** AdamNub nashc RR device tree and kernel at rr-17.0; AdamNub AERA nashc device tree at pinned commit a43777e8ee23a3c0c09a9cbd7a614edb76c3c01c.  
**Status:** Source comparison only. No hardware behavior or recovery build is certified by this document.

## 1. Executive result

The references expose several recovery-specific integration areas that are not yet implemented as production Android/TWRP adapters in Adamz:

1. Recovery boot packaging and target product integration.
2. Recovery-specific init and ueventd composition.
3. A verified nashc block-device and logical-partition profile.
4. A recovery display/input/brightness backend.
5. Recovery USB/ADB configuration and validation.
6. A minimal, dependency-reviewed MediaTek runtime set.
7. Explicitly deferred Trustonic/FBE decryption support.

The universal Adamz code already has read-only identity, sysfs partition discovery, block-node validation, logical metadata parsing, slot metadata parsing, signed profile concepts, and compatibility gating. The gap is not a lack of generic partition abstractions; it is the absence of a complete, built, and device-validated recovery integration that supplies trustworthy platform evidence.

## 2. Reference observations

### RR device tree

The RR BoardConfig declares:
- ARM64 and Cortex-A55 runtime CPU variant.
- MT6785 platform and RM6785 bootloader board name.
- Boot header v2, 2048-byte pages, Image.gz, DTB in boot and separate DTBO handling.
- Dedicated recovery partition declaration and a non-A/B OTA configuration.
- Dynamic super group with system, system_ext, vendor, product and odm.
- Recovery fstab path and RGBX_8888 recovery pixel format.
- MediaTek and Oplus VINTF, touch, ION and vendor integration.

The RR product makefile additionally pulls in extensive Android ROM features: audio, telephony/RIL, IMS, NFC, camera, sensors, overlays, Wi-Fi, Bluetooth, power, thermal, and other Android HAL services. These are not automatically recovery requirements. Each must be excluded unless a concrete recovery feature needs it.

The RR recovery init script sets USB configfs properties and creates preloader aliases from /dev/block/sda and /dev/block/sdb. These aliases are legacy assumptions and must not be copied without runtime evidence of the actual UFS topology and intended device nodes.

The RR ueventd file shows many MTK/Oplus device nodes (touch, Mali, ION, Trustonic, modem, Wi-Fi, Bluetooth, GPS, charger and others). This is a discovery checklist, not a permission list to import wholesale. Recovery should grant only the minimum permissions needed by included services.

The kernel defconfig confirms relevant driver families are enabled in that reference kernel: MT6785, UFS, F2FS, EROFS, ext4, USB gadget/configfs, MTK touch, MTK display, charger/power, ION, Trustonic TEE and inline encryption. Kernel configuration presence does not prove a driver or service is available in the recovery image.

### AERA recovery tree

AERA provides a more directly useful recovery-specific reference:
- BoardConfig with boot-image declarations, recovery partition size declaration, dynamic partitions, filesystem selections, RGBX_8888, and a device recovery fstab.
- Recovery fstab with logical system/vendor/product/system_ext/odm mounts, userdata/cache/metadata, boot/recovery/dtbo/vbmeta, persistent partitions and removable storage.
- Recovery init imports for Wi-Fi, GPU/gralloc and Trustonic/predecrypt services.
- Brightness path /sys/class/leds/lcd-backlight/brightness, with a note to verify the actual maximum on-device.
- Recovery ueventd entries for device nodes.
- Trustonic daemon, keymaster and Gatekeeper assets and firmware registry blobs.

AERA's Trustonic/decryption implementation is reference-only. It must not be copied or enabled in Adamz: encryption/decryption remains disabled until its scheme, key path, vendor licensing, TEE dependencies and safe recovery behavior are independently reviewed and the user explicitly changes that scope.

## 3. Gap classification

| Area | What Adamz has today | Gap exposed by references | Classification / next action |
|---|---|---|---|
| Device identity | Generic verified identity readers and profile contracts | No runtime-certified nashc profile or device adapter | nashc-specific; keep profile detection-only |
| Boot image | Generic Android build declarations exist | No complete target BoardConfig/product/kernel/DTB/DTBO packaging integration | Universal build integration, then nashc adapter |
| Partition discovery | Live Linux sysfs and block-node validation; logical metadata parser | No nashc runtime inventory reconciled against the source fstab and signed profile | Device-specific evidence collection |
| Logical partitions | Generic logical metadata decoding | Need actual super metadata and TWRP logical-partition integration test | Universal Android integration plus device test |
| Boot control | Generic read-only boot metadata parser | RR declares non-A/B; actual device metadata/boot-control path not yet proven | Do not assume A/B; validate device behavior |
| Recovery init | No complete nashc recovery init composition | USB configfs, UFS readiness, display, and service startup must be selected and tested | MTK/common plus nashc-specific |
| ueventd permissions | No certified nashc recovery permission set | Many device nodes appear in ROM reference; only minimal recovery nodes should be selected | MTK adapter with least privilege |
| Display/touch | Adamz UI/rendering framework exists | No nashc recovery minui/display/input/backlight adapter validated | MTK hardware adapter |
| USB/ADB | Generic remote/transfer contracts | No nashc recovery USB gadget/ADB bring-up test | MTK/common recovery adapter |
| Storage/filesystems | Generic storage and partition contracts | Need actual recovery kernel/filesystem module and mount tests for ext4/F2FS/EROFS | Kernel/recovery integration |
| Health/power | Generic capability model | Recovery health HAL and battery/charging source not integrated | Optional MTK adapter |
| Trustonic/FBE | No production decryption integration | AERA bundles proprietary TEE/keymaster assets and prepdecrypt logic | Explicitly deferred; unsupported |
| Vendor services | Platform abstraction exists | Need dependency inventory and licensing review for every recovery binary/blob | Minimal recovery-specific packaging only |
| Build system | Bootstrap stages platform/adamz; host CI validates | Soong build in full Android workspace and recovery executable linkage remain unproven | Universal build gate |

## 4. Items not to copy blindly

- Do not copy ROM-only packages for audio, telephony, camera, NFC, IMS, sensors, face unlock, overlays, RIL or Wi-Fi unless a recovery feature demonstrably needs them.
- Do not copy the /dev/block/sda and /dev/block/sdb preloader symlinks. Discover canonical by-name targets and major/minor identity at runtime first.
- Do not infer physical partition size or safety from BoardConfig constants.
- Do not treat formattable in a reference fstab as authorization for Adamz to format.
- Do not import broad ueventd permissions or privileged services.
- Do not bundle Trustonic, keymaster, Gatekeeper, TEE registry blobs or decryption scripts without provenance, redistribution rights, and a separate security review.
- Do not enable userdata decryption, firmware flashing, preloader writes, NVRAM/NVDATA writes, or other protected-partition writes.

## 5. Recommended implementation sequence

1. Finish universal Android build integration and prove the Adamz Soong modules compile in the pinned TWRP workspace.
2. Define a minimal recovery-only Android target integration, independent of RR ROM product configuration.
3. Add the nashc device adapter and source-audit profile without enabling destructive operations or encryption.
4. Implement read-only runtime inventory and reconcile UFS/by-name, super metadata, filesystem and boot-control evidence.
5. Bring up display, touch, brightness, keys, USB/ADB, and logs one capability at a time.
6. Build and inspect the recovery image, then boot-test with a reversible method.
7. Add optional services only when a real recovery use case and licensing/dependency review justify them.

## 6. Acceptance boundary

This audit is based on source files, not a running nashc device. It does not establish that every declared device node exists, that UFS aliases are correct, that the recovery image fits a live partition, that Trustonic decryption works, or that the device boots an Adamz image.

The universal platform remains the current priority. The nashc-specific adapter and hardware tests begin after the universal Android build integration is complete.
