# Release Qualification Checklist (Sections 15–18)

Items are marked `[x]` **only** when implemented and verified in this repository or CI. Unverified, deferred, or hardware-dependent gates remain `[ ]`.

## 15. Testing & Qualification
- [x] Diagnostics retention unit tests (`posix_diagnostics_retention_manager_tests`)
- [ ] Cross-OS global diagnostics retention qualification (in progress on `audit-remediation`)
- [x] Host concurrency tests (registry race & concurrent no-replace publication in audit framework PR #6)
- [x] Host crash-recovery & fault-injection tests (PR #6 `transaction_recovery_auditor`, `archive_restore_security_auditor`)
- [x] Archive security tests (PR #6 `PosixBackupArchiveStore` & `PosixFileBackupArchive` tampering/traversal/stale recovery)
- [ ] Device compatibility tests on real hardware
- [ ] Native TWRP UI interaction tests on device
- [ ] Live ADB & MTP integration tests on device
- [ ] Physical power-loss qualification across target FTL/storage
- [ ] Real-device testing (boot, touch, storage, reboot, pstore)
- [x] Automated host regression suite (`source-validation.yml` / CTest)
- [ ] Final release qualification sign-off

## 16. Documentation
- [x] Project overview (`README.md`, `docs/system-overview.md`)
- [x] Architecture documentation (`ARCHITECTURE.md`, `docs/master-source-architecture.md`)
- [x] Developer documentation (`CONTRIBUTING.md`, `docs/module-api-contracts.md`)
- [x] User & installation guide (`docs/user-and-installation-guide.md`)
- [x] Device-porting guide (`docs/device-porting-standard.md`, `docs/device-profile-specification.md`)
- [x] Build instructions (`docs/build-pipeline.md`)
- [x] Security documentation (`SECURITY.md`, `docs/security-architecture.md`, `docs/security-audit-framework.md`)
- [x] Backup & restore crash-consistency docs (`docs/file-restore-crash-consistency.md`)
- [x] Diagnostics documentation (`platform/adamz/diagnostics/`)
- [x] Troubleshooting guide & known limitations (`docs/known-limitations-and-troubleshooting.md`)
- [x] Compatibility matrix (`docs/device-validation-matrix.md`, `docs/known-limitations-and-troubleshooting.md`)
- [x] License & attribution documentation (`NOTICE`, `docs/licensing-and-attribution.md`)
- [ ] Final release notes (pending first tagged release)

## 17. Licensing & Third-Party Compliance
- [ ] Apache-2.0 license file adoption for original Adamz Recovery code at agreed final stage
- [x] Preserve upstream licenses (`NOTICE`, `docs/licensing-and-attribution.md`)
- [x] Preserve third-party licenses (no external code re-licensed)
- [x] Machine-readable SBOM generator (`scripts/generate-sbom.py`)
- [ ] Full legal/redistribution audit of final built release images and bundled binaries
- [ ] Document any release-specific license exceptions

## 18. Release & Maintenance
- [x] Release process & branch policy docs (`docs/release-process.md`, `docs/branch-and-release-policy.md`)
- [x] Changelog scaffold (`CHANGELOG.md`)
- [x] Security issue reporting process (`SECURITY.md`)
- [x] Long-term upstream maintenance docs (`docs/upstream-maintenance.md`)
- [x] Build checksum generation in recovery image CI workflow (`sha256sum`)
- [ ] Release artifact signing & provenance attestation
- [ ] First supported-device list (all devices currently experimental/unqualified)
- [ ] Automated post-release update policy enforcement

## Sequential CI Gate Order
1. Host CI (`source-validation.yml` / CMake + CTest) — must pass first.
2. Source & manifest/patch validation (`validate-adamz-tree.py`, `twrp-ui-patch-validation.yml`) — after Host CI.
3. Android Soong smoke validation (`android-soong-smoke.yml`) — after Source Validation.
4. Cleanup & final integrated parallel verification — only after all sequential gates pass.
5. Merge to `main` — only after final review.
