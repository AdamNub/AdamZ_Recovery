# Universal Adamz Recovery completion plan

**Priority:** Universal platform before device-port completion.  
**Current stage:** Source foundations and device-independent implementation.  
**First device:** Realme 8 / nashc, retained as an early integration test only; it does not define the universal architecture or authorize a release.

This plan is an engineering acceptance checklist. A document, interface, mock, host test, Android compile, and hardware test are different evidence levels and must never be reported as interchangeable.

## Working rules

- Keep the Adamz-owned code, manifests, tests, build scripts, and documentation in this repository.
- Reconstruct upstream Android/TWRP projects from the manifest into a clean workspace; do not copy the entire upstream checkout into this Git repository.
- Keep device-specific configuration out of universal modules.
- Keep destructive device operations disabled until the real adapter, fresh evidence, policy/approval, audit, failure handling, and tests are in place.
- Do not mark a phase complete on the strength of documentation or mock tests alone.
- Record every source/build/test result with the commit and workflow run that produced it.

## Phase A — Universal source foundation

- [x] Establish the Adamz-owned repository and module layout.
- [x] Publish the architecture, ownership, trust-boundary, and API-contract documentation.
- [x] Add Repo-based Android/TWRP workspace initialization and source snapshot capture.
- [ ] Review and approve architecture v1.0 and threat model.
- [ ] Complete immutable release manifest: pin every required upstream project, verify every revision, and record license/provenance.
- [ ] Establish SBOM, third-party notices, license policy, static analysis, formatting, and reproducible build metadata.
- [ ] Validate a clean workspace from the documented manifest with no hidden local dependencies.

**Exit evidence:** clean sync, fully resolved immutable project lock, license/provenance report, and reproducible host validation.

## Phase B — Universal Core and trusted operation path

- [x] Core capability registry, operation state machine/coordinator, monitor, journal foundations.
- [x] Recovery Bridge interface and guarded mock-level coordination.
- [x] Deny-by-default policy, scoped approval foundations, audit event contracts.
- [x] Require Core to persist request and allow-decision audit events before Recovery Bridge submission; audit sink failure blocks submission.
- [ ] Complete production-grade authorization lifecycle, durable/tamper-evident audit sink, secret handling, and recovery UI trusted-presence adapter.
- [ ] Implement the universal TWRP adapter behind the Recovery Bridge, without embedding device-specific assumptions.
- [ ] Prove every privileged route from UI, workflows, plugins, remote services, and update services passes through one policy/coordinator boundary.
- [ ] Add crash/restart recovery for in-flight operations and explicitly tested partial/recovery-required outcomes.

**Exit evidence:** integration tests against a fake recovery engine plus an upstream TWRP integration harness; policy-bypass tests for every caller class.

## Phase C — Essential offline recovery workflows

- [x] Workflow models and mock orchestration for inspect/install, backup/restore, wipe, mount, file/archive, logs, ADB/MTP, and reboot.
- [x] Backup streaming, bounded archive storage, digest provider and archive token provider foundations.
- [x] Package signature-verification primitives and install preflight foundations.
- [ ] Production package reader/parser that binds parsed metadata and payload bytes to signed evidence.
- [ ] Persistent package trust store, key rotation/revocation and signed update policy.
- [ ] Production storage-location provider and storage lifecycle integration.
- [ ] Finish real backup/restore providers and recovery-safe interrupted-transaction recovery.
- [ ] Implement install, wipe, format, mount/unmount and reboot adapters through the trusted TWRP bridge.
- [ ] Validate filesystem, sparse image, dynamic partition, slot, and package edge cases in device-independent fixtures.
- [ ] Independently review backup encryption/Vault format before enabling encrypted backup.

**Exit evidence:** end-to-end integration tests with disposable fake block devices and fault injection; no destructive real-device operation enabled by mock success.

## Phase D — Universal device compatibility framework

- [x] Device profile and evidence-backed partition/catalog foundations.
- [x] Read-only Linux/sysfs/block mapping, boot-control and logical-metadata parsing foundations.
- [x] Signed profile envelope/payload and trust-store foundations.
- [ ] Qualify production cryptographic providers and protected monotonic trust anchors.
- [ ] Complete live fstab/GPT/device-mapper correlation and official AOSP fixture comparisons.
- [ ] Define universal fake-device conformance suite and test multiple partition/slot layouts.
- [ ] Define evidence levels and capability negotiation; unknown must remain unsupported.
- [ ] Keep hardware adapters injectable and device implementations in separate device ports.

**Exit evidence:** multiple fake-device profiles pass conformance; cryptographic and mapping claims backed by reviewed fixtures and qualified providers.

## Phase E — Universal UI and extension ecosystem

- [x] Design tokens, themes, glass rendering foundation, dashboard/navigation and workflow screen models.
- [x] Plugin manifest/capability/consent lifecycle foundations.
- [x] Remote-session policy and Developer Studio task-validation foundations.
- [ ] Link the Adamz UI into the actual recovery executable and route every submit action through Core.
- [ ] Complete focus, keyboard, touch, accessibility, localization, low-resolution and orientation validation.
- [ ] Implement and qualify plugin package parsing, signature trust, sandbox host and resource limits.
- [ ] Implement authenticated PC/build-server transport and developer tooling UI.
- [ ] Implement optional cloud/network transports behind offline-safe provider interfaces.
- [ ] Verify optional services can be disabled without affecting essential recovery.

**Exit evidence:** integrated UI on the upstream recovery runtime, accessibility suite, plugin isolation tests, and offline-essential workflow tests.

## Phase F — Universal release candidate

- [ ] Clean full-source sync from immutable lock.
- [ ] Android Soong build of all platform libraries and tests.
- [ ] Host tests, Android tests, static analysis, sanitizer/fuzz evidence where applicable.
- [ ] SBOM, license/attribution audit, provenance, checksums and signed release artifacts.
- [ ] Security/threat-model review and documented known limitations.
- [ ] Reproducible build record and release-candidate acceptance.

**Exit evidence:** reviewed universal platform release candidate. Only after this gate is the project ready to treat device porting as the primary phase.

## Phase G — Device ports (after universal platform RC)

- [ ] Port nashc as the first device.
- [ ] Validate exact partition map, kernel, boot image, display/input, storage, USB and encryption behavior.
- [ ] Build and structurally inspect the recovery image.
- [ ] Boot-test and run controlled recovery operations on hardware.
- [ ] Add further devices through the same conformance and porting contract.

**Exit evidence:** device-specific support statement backed by a boot test and operation test report. A successful compile alone is not device support.

## Status vocabulary

- **Specified:** documentation/contracts exist.
- **Implemented:** source code exists.
- **Host-tested:** device-independent tests pass.
- **Android-built:** Soong compilation/tests pass.
- **Integrated:** connected to the real upstream recovery runtime.
- **Hardware-validated:** tested on the stated physical device.

Use the strongest evidence actually available; never promote a feature to a higher status by inference.
