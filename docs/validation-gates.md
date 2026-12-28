# Adamz Recovery — Validation Gates

## 1. Purpose

Validation gates prevent a successful compile or first boot from being mistaken for a safe, fully supported recovery. Each gate has explicit entry criteria, tests, evidence, and failure behavior.

## 2. Gate model

| Gate | Name | Minimum acceptance |
|---|---|---|
| G0 | Source integrity | All required sources resolve to reviewed revisions; manifest and licensing checks pass. |
| G1 | Build integrity | Clean build succeeds; expected artifacts exist and are structurally valid. |
| G2 | Package integrity | Image contents, boot format, size limits, and SHA-256 are verified. |
| G3 | First boot | Recovery starts reliably; display, touch, keys, power, and logs work. |
| G4 | Read-only discovery | Device identity and runtime storage/partition mapping are confirmed without writes. |
| G5 | Basic services | ADB, storage access, logging, reboot paths, and supported filesystem operations pass. |
| G6 | Controlled operations | Install, backup, restore, cancellation, and failure recovery pass on disposable test data. |
| G7 | Security and release | Authorization, integrity, provenance, limitations, and release review pass. |

A gate may be marked **pass**, **fail**, or **blocked**. Missing evidence is not a pass.

## 3. Required safety rules

- First device tests use reversible boot methods where available.
- Discovery starts read-only.
- No destructive test runs until identity, target mapping, target capacity, and operation authorization have independently passed.
- Never test restore or flashing against a user's only copy of important data.
- Unknown capabilities remain disabled or explicitly labelled unknown.
- A detected partition or device name is not, by itself, permission to write it.
- A failed or interrupted operation must report what completed, what failed, and what state is uncertain.

## 4. Subsystem-specific checks

### Recovery engine
Check mount/unmount behavior, package verification and installation, backup/restore integrity, progress reporting, cancellation semantics, and reboot lifecycle.

### Device adapters
Check identity matching, partition enumeration, storage discovery, slot behavior where applicable, display/input, USB/ADB, power, and filesystem support. Each adapter must fail closed when required information is unavailable.

### Security framework
Check operation authorization, confirmation boundaries, privilege separation, plugin isolation, input validation, secure handling of temporary files, and secret redaction in logs.

### Storage and encryption
Check filesystem detection, mount flags, read-only behavior, metadata handling, and encryption support only against real test devices/data. Do not infer decryption capability from kernel config or fstab flags.

### Optional services
Check that network, cloud, remote management, updater, and plugins can be disabled without affecting essential local recovery. Test offline operation and ensure optional services cannot bypass core authorization.

### User interface
Check navigation, touch targets, scaling, accessibility/readability, progress/error states, interrupted workflows, and consistency between displayed capability and actual engine support.

## 5. Support levels

A device must be assigned the highest level for which evidence exists:

- **Detection-only:** identity is recognized; no operational support implied.
- **Basic recovery:** recovery boots and basic interface/services work.
- **Core operations:** validated package install and/or backup/restore capabilities are explicitly listed.
- **Advanced operations:** additional capabilities such as tested encryption, dynamic partitions, slot handling, or advanced storage features pass their dedicated tests.
- **Certified profile:** full required matrix, security review, reproducible build, and release review pass.

Support is capability-specific. A device may support some operations while others remain unsupported.

## 6. Regression policy

Every fix must add or update a test where practical. Re-run the affected subsystem tests and all dependent gates. Changes to partition handling, image packaging, encryption, authorization, or recovery-engine behavior require broader regression testing.

## 7. Evidence format

Each test record includes test ID, date, device/profile revision, source manifest, artifact SHA-256, preconditions, exact steps, expected and actual results, logs, pass/fail/blocked status, and reviewer. Remove credentials, encryption secrets, personal files, and other sensitive data before sharing logs.
