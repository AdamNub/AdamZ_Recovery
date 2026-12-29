# nashc MediaTek Integration Boundary

**Target:** Realme 8 4G / RMX3085 / nashc  
**SoC family:** MediaTek MT6785 (Helio G95)  
**Status:** Porting boundary and source-audit plan; no hardware adapter is certified.

## 1. Layering

MediaTek support must not be embedded in the device-independent Adamz core. Keep the integration in three layers:

1. **Universal Adamz contracts** — identity, partition discovery, boot control, storage, display/input, USB, power, and structured capability reporting. These APIs must not include MTK headers or hardcode MTK device paths.
2. **MediaTek platform adapters** — recovery-compatible implementations for facilities genuinely shared by supported MediaTek platforms. Each adapter declares its supported SoC/bootloader/kernel range and dependencies.
3. **nashc device profile and overrides** — RMX3085-specific fstab, partition evidence, boot-image packaging, init rules, display/input configuration, and any required per-device quirks. A device override must not silently change another MTK target.

Do not create a generic MTK adapter merely to wrap an unverified vendor binary. Each adapter must have an identified interface, source provenance, build integration, test coverage, and a fail-closed unsupported path.

## 2. nashc source evidence

The current reference sources are the rr-17.0 nashc device, vendor, and kernel trees recorded in README.md and partition-and-boot-audit.md. They are ROM build inputs and reference material, not an approved recovery dependency set.

The existing device configuration declares MT6785/RM6785, ARM64, a Linux 4.19-family kernel, Image.gz, boot header v2, DTB-in-boot and separate DTBO handling. These declarations must be checked against the selected recovery boot chain and actual device before packaging.

The reference fstab and BoardConfig describe physical and logical partition names, dynamic partitions, filesystem choices, and protected MediaTek/Oplus partitions. They do not establish a safe runtime block map. Runtime sysfs, by-name links, device-node major/minor values, partition capacities, and super metadata must be captured read-only and reconciled before any write capability is enabled.

## 3. Hardware integration workstreams

| Workstream | Recovery responsibility | Acceptance evidence |
|---|---|---|
| Boot chain | Parse/package the actual boot/recovery image layout, kernel, DTB and DTBO correctly | Image inspection and controlled boot test |
| Partition topology | Discover UFS/block devices, by-name mappings, super metadata and logical partitions | Runtime inventory reconciled with signed profile |
| Boot control | Determine actual slot/boot-control behavior; expose only verified operations | Read-only metadata and controlled reboot tests |
| Display and touch | Initialize panel, backlight, orientation and input using recovery-compatible components | Repeatable display/touch/key tests |
| Storage and filesystems | Detect supported filesystems and mount only verified targets | Controlled mount/unmount tests |
| Encryption/TEE | Identify FBE/metadata encryption and Trustonic/TEE dependencies | Successful repeatable decryption test; otherwise report unsupported |
| USB and ADB | Validate USB gadget, ADB and optional transfer services in recovery | Host enumeration and transfer tests |
| Power and thermal | Read battery/charging/thermal state where exposed | Sensor readings compared with device state |
| Vendor services | Include only services required by recovery and proven compatible | Dependency audit, licensing review and boot tests |

## 4. Protected and unsupported by default

Calibration, identity, radio, secure-boot, preloader, NVRAM/NVDATA, and firmware partitions are protected. Their presence in a source fstab or device tree does not authorize backup restoration, erase, format, or flashing.

Encryption/decryption, Trustonic key access, boot-control writes, firmware flashing, and any partition write remain unsupported until the exact implementation and target are independently verified. Missing hardware support must be reported as unsupported, not worked around with guessed paths or copied ROM init actions.

## 5. Implementation order

1. Complete universal workspace staging and Android build integration.
2. Build a read-only nashc hardware inventory and compare it with the profile.
3. Port the minimum boot, display/input, USB and storage recovery dependencies.
4. Compile against the selected TWRP baseline and inspect the recovery image.
5. Perform controlled boot and read-only discovery validation.
6. Add each optional hardware capability only after its own tests pass.

The nashc port is not a prerequisite for claiming the universal core architecture is device-independent, and a successful nashc boot is not evidence that every recovery feature is supported.
