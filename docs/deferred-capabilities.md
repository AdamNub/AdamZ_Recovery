# Adamz Recovery — Deferred Capabilities and Enablement Gates

**Status date:** 2027-01-02  
**Rule:** an interface, UI route, Soong declaration, host test, or orchestration seam does not enable a capability. Every item below remains disabled until its listed implementation, security, integration, and validation gates are satisfied.

## Mutating recovery operations

| Capability | Current state | Required before enablement |
|---|---|---|
| Native TWRP flash/install | Blocked by the Adamz TWRP patch | Core workflow mapping for the exact package, target, slot and operation; scoped one-time approval; production runtime binding; archive/signature verification; failure recovery; Soong and device qualification |
| Native TWRP wipe/format | Blocked by the Adamz TWRP patch | Core-mediated target resolution; explicit destructive-risk approval; partition/filesystem allowlist; transactional or independently reviewed destructive semantics; device-specific fault testing |
| Native TWRP nandroid/restore | Blocked by the Adamz TWRP patch | Core workflow mapping, verified backup provenance, transactional writer, exact target binding, approval and rollback/recovery qualification |
| Native TWRP fix-contexts | Blocked by the Adamz TWRP patch | Core authorization, narrowly scoped target and policy validation, failure handling, and device qualification |
| File/folder restore | Disabled unless an exact backup/target policy explicitly qualifies it | Stable restart-verifiable filesystem identity; safe descriptor-relative extraction; collision and path validation; durable journals; crash/power-loss recovery; scoped approval; supported-filesystem qualification; Soong and device tests |
| Partition restore/write | Disabled | Production transactional block writer; validated staging, rollback and interruption semantics; exact partition identity; signed/verified image provenance; destructive approval; hardware fault testing |
| Erase/format and partition management | Disabled | Device profile trust, partition map validation, Core authorization, explicit user confirmation, verified target identity, recovery from interruption, disposable-device qualification |
| Encrypted backup/restore | Disabled | Reviewed cryptographic design, key derivation/storage and recovery lifecycle, authenticated format, secure deletion policy, independent security review and tests |

## Diagnostics

| Capability | Current state | Required before enablement |
|---|---|---|
| Installed-ROM diagnostics service | Not production-enabled; init and SELinux files are templates | Trusted installer identity handoff; target-specific source labels and enforcing SELinux qualification; Android Soong build; permission/source-access review; privacy review; forced boot-failure/loop tests; storage-full and power-loss tests |
| Cross-pool 4 MiB retention | Shared cross-OS coordination hook (`ConfigureSharedRetention`, `--recovery-archive`), recovery-time global reconciliation and local 2 MiB caps are host-tested | Android SELinux and verified mount/owner handoff, adversarial concurrency and crash tests on device before production enablement |
| Diagnostic viewing/export | `adamz_logs` Logs Center page, `LogsCenterPresenter`, full-history filtered search, viewer redaction and controlled `PosixDiagnosticExportWriter` are host-tested | End-to-end TWRP UI authorization, privacy-reviewed redaction, trusted destination selection, share-sheet handoff and device validation |

## Runtime and device integration

- Production Recovery Bridge backend and concrete TWRP form-input, scoped-approval, submission-observer, storage-location, device-catalog, mapping-evidence, block-reader, clock and mount-identity providers.
- Stable filesystem identity must be supplied by a trusted device adapter and revalidated after restart; process-local mount generations are not persistent identity.
- Device-specific profile, partition map, kernel/recovery configuration, storage adapters, image packaging, artifact/hash verification, hardware boot and recovery-device validation.
- Licensing/provenance, security review, release review and branch-protection verification.

## Licensing and provenance

- Apache-2.0 is the selected license for original Adamz Recovery code. Add the top-level license files and original-code notices only when the universal recovery platform is complete.
- Preserve every upstream and third-party license and notice; do not apply Apache-2.0 to separately licensed components.
- Complete license/provenance review before release approval.

## Validation policy

- Keep all features above disabled or blocked until their exact gates pass.
- Build-only Soong evidence is not Android test execution or device validation.
- Host tests do not prove Android SELinux access, mount identity, filesystem durability, power-loss behavior, or hardware safety.
- Do not enable a feature because a UI page, dispatcher, C ABI hook, adapter interface, or test double exists.
- Record each gate's implementation commit, CI evidence, Android build evidence, device evidence, and reviewer approval before changing its state.
- Repository branch protection and ruleset enforcement could not be verified through the available repository endpoints. A maintainer must verify that `main` requires successful Host CI, Source Validation, Soong smoke and TWRP patch validation, disallows force-push/bypass, and protects the default branch before release.
