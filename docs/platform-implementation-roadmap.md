# Adamz Recovery Platform Implementation Roadmap

Status: approved order; all items are planned unless marked implemented in the project tracker.

Device-specific porting remains deferred until the universal platform and device-independent tests are complete. This roadmap does not imply all planned source repositories have already been created.

## Gate 0 — Architecture freeze
- [x] Master source architecture defined.
- [x] Repository responsibilities defined.
- [x] Module API contracts defined.
- [x] Dependency and trust boundaries defined.
- [ ] Architecture review and version 1.0 approval.
- [ ] Threat-model review.

Exit: no unresolved ownership or trust-boundary conflicts.

## Gate 1 — Source foundations
- Create repository set only when first implementation is ready.
- Select the supported TWRP baseline and record license/provenance.
- Implement shared interface definitions and API versioning.
- Establish coding standards, formatting, static analysis, CI, tests, SBOM and source lock.
- Build a minimal integration harness against upstream TWRP.

Exit: clean source sync and reproducible host-side build/test of the integration harness.

## Gate 2 — Core and recovery bridge
- Module lifecycle and registry.
- Typed operation coordinator and event model.
- Capability registry.
- Recovery Bridge abstraction and TWRP adapter.
- Structured errors, operation journal and diagnostics.
- Mock device adapter for device-independent tests.

Exit: simulated install/mount/backup/wipe workflows pass validation without hardware writes.

## Gate 3 — Security foundation
- Authorization and scoped approval.
- Policy evaluation and capability broker.
- Secure secret references.
- Audit logging and redaction.
- Integrity/signature verification primitives.
- Threat-model and misuse-case tests.

Exit: privileged requests cannot bypass policy through UI, plugin, remote, or service paths.

## Gate 4 — Universal UI (prototype exit complete; device validation and GPU refraction remain pending)
- [x] Design tokens, typography, spacing and motion validation foundations; TWRP minui rounded glass renderer with shared per-frame software backdrop blur added; GPU refraction and richer icon catalog pending; software radial chromatic dispersion and Fresnel edge lighting implemented.
- [x] Software Liquid Glass surface component and TWRP minui renderer (backdrop blur, tint, shadow, Fresnel edge and chromatic dispersion); GPU refraction pending.
- [x] Capability-filtered navigation and dashboard model; TWRP dashboard, four-item dock and appearance page overlay added; device touch/accessibility validation pending.
- [x] Theme-level contrast/reduced-motion validation and persisted TWRP appearance presets; full focus/keyboard/accessibility validation pending.
- [x] Typed workflow screen models for all twenty workflow kinds; submit/progress/cancel delegate to the Core workflow coordinator.
- [x] Mock-backend workflow and failure-state tests; TWRP dashboard navigation is Core-validated, while native submit handlers remain a later adapter gate.

Exit: complete navigation and workflow prototypes operate against mock services.

## Gate 5 — Core recovery workflows (simulated-backend exit complete; production Recovery Bridge remains deferred)
- [x] Package inspection and installation preflight/submit orchestration (simulated backend).
- [x] Backup/restore orchestration (metadata, target and approval checks).
- [x] Wipe and mount workflows (risk-classified and confirmation-gated).
- [x] File manager and archive operations (provider-scoped references and traversal rejection).
- [x] Reboot/lifecycle and log viewer workflow contracts.
- [x] ADB/sideload/MTP workflow contracts where upstream supports them.
- [ ] Production Recovery Bridge/TWRP backend for all operations; intentionally deferred until universal compatibility and device-independent safety gates are complete.

Exit: integration tests pass with simulated partitions and test artifacts; no device-specific flash claim.

## Gate 6 — Advanced local services
- Adamz Vault format and cryptographic review.
- Backup catalog and integrity verification.
- Storage providers and local OTG support.
- Update metadata and package verification.
- Developer tools and diagnostics.

Exit: offline local workflows pass; cryptographic design independently reviewed before Vault implementation is accepted.

## Gate 7 — Optional connected services
- Network abstraction.
- Cloud provider adapters.
- PC Bridge and remote sessions.
- Plugin runtime, SDK, permission broker and marketplace metadata.
- Update Center network checks.

Exit: optional services can be disabled; network/remote tests prove authorization and failure containment.

## Gate 8 — Universal compatibility framework
- Device profile schema.
- Hardware adapter contracts.
- Partition and boot capability model.
- Compatibility evidence and certification levels.
- Fake-device conformance suite.

Exit: at least one mock profile passes conformance; real hardware validation remains a later per-device gate.

## Gate 9 — Platform release candidate
- Full test suite, static analysis and security review.
- SBOM and license audit.
- Reproducible source lock and build record.
- Documentation and migration policy.
- Signed artifacts and release verification.

Exit: platform release candidate accepted for device-porting work.

## Gate 10 — Device-porting phase (intentionally later)
Only after Gate 9:
- Create device-specific repository.
- Port device configuration and hardware adapters.
- Validate partition map, boot image and encryption.
- Build and boot on target hardware.
- Run TeamWin-derived device functional checks plus Adamz-specific security and failure tests.

## Progress reporting rule

Each feature is tracked in one of four states: planned, in progress, implemented, verified. Documentation does not count as implementation; compilation does not count as runtime verification; simulated tests do not count as hardware certification.
