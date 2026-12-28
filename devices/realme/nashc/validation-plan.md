# Realme 8 4G — Adamz Recovery Validation Plan

## 1. Current status

This is a test plan, not a claim that Adamz Recovery currently boots or passes these tests on RMX3085.

## 2. Test sequence

### A. Build and artifact checks
- Confirm manifest and project revisions.
- Confirm the device profile revision.
- Verify kernel image and DTB/DTBO packaging.
- Check recovery ramdisk contents and fstab selection.
- Record image size and SHA-256 checksum.
- Ensure the image does not exceed the verified target partition capacity.

### B. First boot
- Boot using a reversible, documented test method.
- Confirm recovery startup and stable UI.
- Capture kernel and recovery logs.
- Confirm display orientation, resolution, brightness, and touch.
- Confirm physical key behavior and power handling.
- Verify no unexpected reboot or watchdog reset.

### C. Read-only device discovery
- Confirm runtime identity matches RMX3085/nashc.
- Enumerate UFS and by-name devices.
- Record partition sizes and canonical paths.
- Inspect super metadata and logical partitions.
- Confirm boot, recovery, DTBO, vbmeta, metadata, and userdata mapping.
- Compare observations against the profile and fstab.

### D. Basic recovery services
- Validate /tmp and recovery storage.
- Validate USB enumeration and ADB connection.
- Test MTP or file transfer only if implemented.
- Validate logs and reboot menu destinations.
- Confirm unsupported features are clearly disabled.

### E. Storage and encryption
- Validate read-only mounts first.
- Test supported filesystems using non-critical test data.
- Establish the exact userdata encryption scheme.
- Verify any required TEE/Trustonic dependencies and key access.
- Do not claim decryption support until real encrypted userdata has been successfully decrypted and the test is repeatable.

### F. Controlled recovery operations
Only after the preceding stages pass:
- Install a known-good test package.
- Back up a disposable test partition or test dataset.
- Restore the test data and compare integrity.
- Test operation cancellation and partial-failure reporting.
- Validate reboot to the intended target.

Never use a user's only copy of important data as a test target.

## 3. Required evidence

Each test run records:
- Device model and codename.
- Profile ID and revision.
- Source manifest and project commits.
- Recovery image checksum.
- Test stage, exact procedure, and result.
- Relevant logs with secrets and personal data removed.
- Known limitations and reviewer.

## 4. Release gate

The nashc profile may be marked supported only for capabilities that pass the relevant tests. A successful boot alone is a bootable status, not full recovery certification.
