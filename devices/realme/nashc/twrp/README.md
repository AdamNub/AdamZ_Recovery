# nashc TWRP device configuration

This is the initial, conservative TWRP device configuration for Realme 8 4G
(RMX3085 / RMX3085L1 / nashc), MediaTek MT6785.

## Deliberate scope

- ARM64, MT6785 and boot-header-v2 packaging declarations are sourced from the
  existing nashc device tree and AERA reference.
- The initial fstab exposes logical system partitions read-only, plus metadata
  and cache read-only.
- Userdata is intentionally omitted: FBE/metadata decryption is not validated.
- Raw boot, recovery, DTBO, vbmeta, modem, Trustonic, preloader, NVRAM and other
  firmware/control partitions are intentionally omitted from the fstab.
- No broad ueventd permissions or UFS sda/sdb aliases are copied.
- Fastbootd, crypto, FBE decryption and write-capable filesystem operations are
  disabled.

## ADB access and security boundary

The nashc recovery build intentionally uses the `twrp_nashc-eng` build variant
and retains full root ADB access. The pinned TWRP init rules start adbd with
the recovery root security label when `ro.debuggable=1`. This is an explicit
recovery maintenance and debugging requirement; it is not disabled by the
AdamZ GUI action policy.

Root ADB is a privileged operator interface. A process with an authorized root
ADB shell can invoke low-level tools and native commands outside the GUI action
dispatcher. Therefore the GUI/ORS action gate must not be described as
protecting against a malicious or compromised ADB host. Connect only trusted
hosts and treat an authorized root ADB session as full control of recovery and
the device. The GUI action gate still blocks unqualified theme-triggered
native actions and automatic recovery scripts; it does not sandbox root ADB.

## Build provenance and limitations

The kernel source is synchronized as a pinned reference project and staged to
kernel/realme/nashc by scripts/stage-nashc-device-tree.sh. The device
configuration is copied from this repository into device/realme/nashc.
Both staged inputs are stamped with their source revisions.

This is a build integration starting point, not a certified recovery port.
The boot header, DTB/DTBO handling, kernel toolchain, partition paths, display,
touch, USB and all runtime hardware behaviour must be verified on an RMX3085
before a flashable image or destructive capability is approved.
