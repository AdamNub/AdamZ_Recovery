# Step 4 — Universal Device-Porting Standard

**Document:** Device Porting Standard v1.0  
**Status:** Architecture specification; implementation and device certification are separate work.

## 1. Objective

Define a repeatable method to bring different Android devices to Adamz Recovery without embedding device-specific assumptions in the platform core.

The architecture uses:
1. Device identity and detection.
2. A reviewed device profile.
3. A profile validator and capability model.
4. Stable platform-facing device APIs.
5. Hardware and recovery adapters.
6. Device-specific validation and certification evidence.

## 2. Non-negotiable safety rules

- Detection is not authorization. Identifying a model never by itself authorizes formatting, flashing, wiping, or partition-table changes.
- Never infer a destructive target from a codename, partition-name similarity, or a guessed block path.
- Partition maps must come from verified device-specific sources and be validated against the running device.
- Unknown, conflicting, incomplete, or stale profile data must fail closed for destructive operations.
- Read-only inspection should remain available where safe.
- A profile must declare unsupported capabilities explicitly; the UI must not imply that an unavailable feature works.
- Recovery must remain usable offline. Network services and plugins are not prerequisites for core recovery operations.

## 3. Device identity

A device profile should define:
- Manufacturer and marketed model.
- Device codename and known aliases.
- Board/platform identifiers where reliable.
- Hardware revision constraints where relevant.
- Expected boot/recovery environment identifiers.
- Profile version and maintainer information.

Identity matching should use multiple independent identifiers when available. Ambiguous matches must ask for manual confirmation or enter a restricted mode. A profile must not be selected solely because one property such as a product name matches.

## 4. Capability model

Capabilities are declared individually and have explicit states:
- `supported-tested`: implemented and passed the required device tests.
- `supported-untested`: implementation exists but required validation is incomplete; disable risky actions.
- `unsupported`: not implemented or known not to work.
- `unknown`: evidence is insufficient; treat as unsupported for risky actions.

Examples include partition backup/restore, logical partition access, slot management, filesystem mounting, encryption handling, USB transfer, ADB, display, touch, haptics, reboot targets, and boot image operations.

## 5. Compatibility levels

- **Detection-only:** device identity is recognized; no claim of operational support.
- **Basic recovery:** recovery boots and provides safe inspection and logs.
- **Core operations:** tested mounting, package installation, backup/restore for declared targets, and reboot behavior.
- **Advanced operations:** only specifically validated features such as logical partitions, slot switching, encryption workflows, or specialized boot image handling.
- **Certified profile:** all required tests for the declared support scope pass and evidence is recorded.

A device must never be described as fully supported merely because the recovery image boots.

## 6. Porting workflow

1. Collect authoritative device information and source provenance.
2. Create a device profile with unknown capabilities left explicitly unknown.
3. Implement or select the required hardware adapters.
4. Build a bootable recovery image.
5. Verify identity and profile selection.
6. Run read-only hardware and partition inspection.
7. Validate mounts and non-destructive workflows.
8. Test backup/restore and installation only on controlled test data and known-safe targets.
9. Run failure and reboot tests.
10. Publish test evidence and assign a compatibility level.

## 7. Device support ownership

Every supported profile must identify a maintainer or team, profile revision, source provenance, test date, known limitations, and the exact recovery/platform baseline used for validation.
