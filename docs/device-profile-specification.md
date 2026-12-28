# Device Profile Specification

## 1. Purpose

A device profile is a versioned, reviewable declaration of device identity, verified hardware facts, partition layout, capabilities, and adapter configuration.

The profile is not an executable script and must not be allowed to issue arbitrary shell commands.

## 2. Required sections

A profile should contain these logical sections:

| Section | Contents |
|---|---|
| Schema | Profile schema version and profile revision |
| Identity | Manufacturer, model, codename, aliases |
| Platform | SoC, architecture, board identifiers |
| Boot | Boot/recovery image format and boot constraints |
| Partitions | Verified partition identifiers and layout metadata |
| Slots | Slot scheme and validated slot behavior |
| Filesystems | Supported filesystem types and mount options |
| Encryption | Explicit decryption capabilities and requirements |
| Hardware | Display, touch, buttons, USB and other relevant devices |
| Adapters | Adapter identifiers and configuration |
| Capabilities | Per-feature support state and evidence |
| Provenance | Sources, maintainer, validation date and test baseline |

## 3. Illustrative profile

This JSON is a conceptual example, not a valid profile for a real device. Placeholder values must not be used for flashing or partition operations.

```json
{
  "schema_version": 1,
  "profile_id": "example-manufacturer/example-device",
  "profile_revision": 1,
  "identity": {
    "manufacturer": "Example",
    "model": "Example Device",
    "codename": "example",
    "aliases": []
  },
  "platform": {
    "architecture": "arm64",
    "soc": "unknown",
    "board_id": "unknown"
  },
  "boot": {
    "recovery_format": "unknown",
    "slot_scheme": "unknown"
  },
  "partitions": {
    "source": "not-yet-verified",
    "entries": []
  },
  "capabilities": {
    "mount_data": "unknown",
    "decrypt_data": "unknown",
    "logical_partitions": "unknown",
    "slot_management": "unknown"
  },
  "adapters": {},
  "provenance": {
    "maintainer": "unassigned",
    "validated_on": null,
    "test_record": null
  }
}
```

## 4. Partition metadata

Partition entries must identify a verified partition by its stable device-specific identity and record only evidence-backed properties, such as:
- Partition name and role.
- Physical or logical classification.
- Block-device identity or validated logical mapping.
- Filesystem, if applicable.
- Slot association.
- Size and alignment constraints, where verified.
- Whether the operation is read-only, backup-capable, restore-capable, or not supported.

Do not assume that Android partition names map to the same physical layout across devices. Dynamic partitions, metadata, A/B slots, virtual A/B, and device-specific layouts require explicit handling.

## 5. Validation and integrity

- Validate the profile against a versioned schema before use.
- Reject unknown schema versions.
- Reject malformed paths, duplicate identifiers, invalid enums, and contradictory declarations.
- Validate profile identity against the running device.
- Compare critical partition information with trusted runtime observations.
- Require reviewed provenance for changes to destructive-operation metadata.
- Keep profile signing and trust-root design separate from ordinary profile parsing; define it before distributing privileged third-party profiles.

## 6. Profile lifecycle

Profiles move through draft, review, test, supported, deprecated, and withdrawn states. A new revision must not silently inherit certification from an older revision when identity, partitions, boot, encryption, or adapter behavior changes.
