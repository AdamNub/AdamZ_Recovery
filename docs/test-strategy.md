# Adamz Recovery — Test Strategy

## 1. Test layers

Testing is organized from inexpensive source checks to real-device validation. Hardware-dependent claims cannot be satisfied by host tests or emulators alone.

### A. Source and configuration tests
- XML parsing and manifest structure.
- Required project and revision resolution.
- Device profile schema and required-field validation.
- Duplicate/conflicting paths and configuration detection.
- License/header and third-party attribution checks.
- Static analysis and formatting checks for supported source languages.

### B. Unit tests
Test isolated logic such as device identity parsing, capability-state evaluation, operation state machines, progress/error mapping, profile parsing, and validation rules. Tests must include malformed, missing, and contradictory inputs.

### C. Integration tests
Test platform APIs against the recovery engine using controlled fixtures or test doubles where hardware is unavailable. Verify authorization boundaries, operation sequencing, cancellation, partial failure, and error propagation.

### D. Packaging tests
Inspect the generated boot/recovery image, ramdisk contents, fstab placement, kernel and DTB inclusion, image format, compression, and size. Compare packaged contents against the selected device profile.

### E. Hardware tests
Run on the actual target device. Validate boot, display, input, storage, partition discovery, USB/ADB, filesystem operations, and only then controlled recovery operations.

### F. Regression tests
Maintain repeatable tests for every previously fixed defect. A change affecting shared recovery behavior must be checked against all available reference targets, not just the device used during development.

## 2. Test environments

Use three distinct environments:
1. **Host environment:** source validation, unit tests, static checks, build and package inspection.
2. **Virtual or emulated environment:** only tests that the environment faithfully supports; never use it as proof of physical partition, kernel driver, encryption, or hardware behavior.
3. **Physical device lab:** controlled devices with known firmware, documented boot state, safe recovery method, and disposable test data.

Record environment differences in test reports.

## 3. Test data and safety

- Use synthetic packages and disposable datasets for destructive-operation tests.
- Keep known-good firmware and a documented recovery path available.
- Capture before/after hashes when validating backup and restore integrity.
- Never include user credentials, personal files, encryption keys, or private tokens in fixtures or logs.
- Tests must not silently fall back from a verified target to a guessed target.

## 4. Automation policy

CI should run host-side checks on every proposed change where practical: manifest validation, profile validation, unit tests, static analysis, and build/package checks for configured targets.

Hardware tests require explicit device-lab execution and signed or attributable test reports. CI must not claim physical-device coverage when no device was attached and tested.

A failed required check blocks merge or release. Any exception must be documented with scope, reason, risk owner, and expiry; safety-critical checks cannot be waived for a release.

## 5. Test report template

For each run, record:
- Test run ID and timestamp.
- Repository commit and manifest revision.
- Target profile ID/revision and physical device identity (where applicable).
- Host/device environment and tool versions.
- Build artifact and SHA-256.
- Test cases executed and skipped.
- Results: pass, fail, or blocked.
- Logs and relevant evidence with secrets removed.
- Known defects, limitations, and reviewer.

## 6. Initial nashc test priorities

For Realme 8 4G (RMX3085/nashc), prioritize:
1. Reproducible image packaging and verified image size.
2. Reversible first boot and stable display/touch/input.
3. Read-only runtime identity and partition discovery.
4. ADB/USB and recovery storage.
5. Read-only filesystem checks.
6. Controlled install and backup/restore using disposable data.
7. Encryption/decryption only after the actual scheme and required TEE support are established.

The existing ROM device tree, kernel configuration, and fstab are source evidence, not proof that Adamz Recovery supports every listed capability.
