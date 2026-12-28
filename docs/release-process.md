# Adamz Recovery — Release Process

## 1. Release channels

- **Development:** frequent integration builds; may be incomplete and must not be represented as stable.
- **Test candidate:** feature-frozen build intended for a defined device/profile and validation cycle.
- **Stable:** reproducible build that passed all required gates for the exact device and listed capabilities.

A release is always target-specific. “Universal” describes the platform architecture, not a promise that one image safely supports every device.

## 2. Candidate requirements

Before creating a candidate:
- Select and pin all source revisions.
- Confirm license and attribution obligations.
- Validate the target profile and build configuration.
- Produce a clean build and inspect the packaged image.
- Generate provenance and SHA-256 checksum.
- Publish known limitations and the exact supported capabilities.
- Define the test plan and safe installation/boot method.

## 3. Stable release gates

A stable release requires:
1. G0–G7 validation gates passed for the claimed capabilities.
2. Reproducible build record and complete source provenance.
3. No unresolved critical or high-severity safety/security defect affecting the release.
4. Successful regression tests for affected subsystems.
5. Device-specific installation and recovery instructions reviewed.
6. Release notes, limitations, checksum, and artifact verification published.
7. Maintainer approval recorded.

A boot-only build cannot be labelled fully supported. Encryption, dynamic partition, slot, or other advanced support must be stated individually and backed by test evidence.

## 4. Release artifacts

Each release should publish:
- Target and device codename.
- Version and release channel.
- Recovery image and any required companion artifacts.
- SHA-256 checksum for each artifact.
- Source manifest commit and project revision lock record.
- Build environment and toolchain record.
- Validation report and support-level statement.
- Installation instructions, rollback/recovery guidance, and known limitations.
- License notices and third-party attribution.

Do not publish secrets, private signing keys, user data, or unredacted sensitive logs.

## 5. Signing and integrity

The project must define and review its artifact-signing model before distributing signed releases. Keep private signing keys out of source control and build logs; restrict access and document key rotation and compromise response. Until signing is implemented, publish checksums as integrity aids without claiming they authenticate the publisher.

## 6. Updates and rollback

Update Center must verify package integrity and target compatibility before offering an update. Installation requires user approval and must use the same authorization and safety checks as other privileged operations.

Rollback may be advertised only where the target's boot/recovery layout and update method make it technically supported and tested. Never promise universal rollback.

## 7. Defect response and withdrawal

If a release is found unsafe or materially defective:
- Mark the affected release and capabilities as withdrawn or affected.
- Publish a clear advisory and affected versions/devices.
- Stop offering the affected update where possible.
- Provide a verified recovery or mitigation path.
- Correct the defect, add regression coverage, and issue a replacement release with new provenance.

## 8. Current status

No Adamz Recovery development, candidate, or stable binary release exists yet. This document defines the intended process only.
