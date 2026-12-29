# Adamz Recovery — Foundation Completion Gates

**Status date:** 2026-12-29  
**Scope:** universal, device-independent foundations only. This document does not certify a bootable recovery or a supported device.

## Completion rule

A foundation workstream is complete only when its source, declared build integration, automated tests, and evidence agree. A design document or a green host test alone is not enough. The four workstreams below are deliberately separated from later Android integration and hardware-release gates.

## 1. Universal architecture and repository

### Implemented evidence
- Modular Adamz source tree with public headers and implementation units for core coordination, security, workflows, UI, storage, backup, install/update, networking, remote sessions, customization, plugins, developer tooling, and device-framework abstractions.
- Canonical `libadamz_core` Soong module and CMake host build source parity.
- Validator checks module uniqueness, source existence, CMake/Soong source parity, and required Soong test declarations.
- Host CI has passed **61 tests** in run `52527194359`, including the backup mount lifecycle bridge and adapter tests. The startup coordinator source and a dedicated test are now added to CMake and Soong; their first CI run is pending.

### Remaining foundation work
- Run a real Android Soong compile against the pinned Android/TWRP workspace; declaration validation is not compilation.
- Resolve any Android-only compiler/linker issues discovered by that build.
- Verify the recovery-side dependency boundary and final module graph from generated Soong metadata.

**Status:** source architecture and host validation are implemented; Android build integration remains unverified.

## 2. Source manifests and synchronization

### Completed evidence
- Full Repo synchronization completed successfully on GitHub Actions on 2026-12-29: **251 projects**, approximately **47 GiB**.
- Resolved checkout provenance was captured and checked against the manifest.
- The committed universal lock contains **249 projects**, each pinned to a full immutable 40-character SHA.
- The two nashc-specific reference repositories are excluded from the universal platform lock and recorded separately under `reference/`.
- The TWRP recovery and vendor project revisions are pinned and checked by the manifest validator.
- A generator creates the immutable Repo `extend-project` overlay from the committed lock.

### Remaining foundation work
- The generated `extend-project` overlay has been parsed by the actual Repo manifest parser; CI verifies all 249 project paths and revisions resolve to the immutable lock.
- Run a clean universal-only workspace sync using `scripts/init-platform-source.sh` and archive its provenance as a separate CI result.
- Keep licensing/provenance review separate from source synchronization.

**Status:** full 251-project source sync, 249-project immutable lock, lock generation, and Repo-parser equivalence are complete and CI-verified. A separate clean universal-only reconstruction remains open. The lock intentionally remains `release_lock_complete: false`.

## 3. UI and Liquid Glass dashboard

### Implemented evidence
- Adamz glass renderer, minui canvas adapter, panel factory, dashboard, navigation/workflow presentation and theme foundations exist in the platform tree.
- TWRP integration patches are pinned to the selected upstream base and have passed patch-application and XML validation.
- The Soong UI adapter declaration is consolidated; source validation checks its sources, include paths, core/minui dependencies, and patched GUI linkage.
- `CoreWorkflowSubmissionDispatcher` now connects validated native-form action requests to `WorkflowSubmissionAdapter` and `RecoveryWorkflowCoordinator`; host tests cover capability and risk downgrade rejection.
- Host UI renderer/workflow tests are part of the passing host suite.

### Remaining foundation work
- Wire concrete TWRP form-input, scoped-approval and submission-observer providers into the native runtime, then connect the production Core Recovery Bridge backend and validate it with fresh device evidence.
- Prove navigation/action dispatch against the patched TWRP GUI in an Android Soong build.
- Validate rendering, touch, scaling, and lifecycle on a real recovery display; visual host tests cannot establish hardware behavior.

**Status:** UI framework and patch foundation are implemented and statically/host validated; production runtime dispatch and device rendering remain open.

## 4. Backup and storage foundations

### Implemented evidence
- Streaming backup service uses bounded chunks, verified device/catalog generation, scoped one-time approval, archive transactions, SHA-256 digest sessions, revalidation before commit, and read-back verification.
- POSIX archive store uses opaque references, descriptor-relative no-follow access, bounded manifests, staged writes, fsync and atomic publication, plus guarded stale-transaction cleanup.
- `BackupArchiveStartupRecovery` and `StartupGatedBackupArchiveStore` gate archive creation until stale staging cleanup succeeds for the current mount. The gated store now tracks active transactions, serializes begin/write/commit with mount invalidation, aborts active transactions on unmount, and rejects writes/commits after readiness is revoked.
- Verified catalog backup source rechecks catalog/mapping evidence and limits reads to bounded regions.
- Storage foundation includes provider registries, opaque-ID file facade, paginated listing/metadata, mount-state monitor, filesystem-provider compatibility checks, and a read-only management facade.
- Host tests cover backup preflight, streaming service, archive store, digest/token providers, startup recovery gating, storage registry, file facade, mount monitor and filesystem management.

### Remaining foundation work
- Wire production storage-location, CSPRNG, clock, device-catalog, block-reader and approval adapters into a recovery runtime.
- Add concrete filesystem adapters only after filesystem-specific safety review and tests.
- The pinned TWRP patch now emits mount-success and unmount-start events from the relevant `TWPartition::Mount` and `TWPartition::UnMount` paths. A small C ABI bridge and `BackupMountLifecycleAdapter` connect those events to `StartupGatedBackupArchiveStore`; host tests cover registration, opaque destination resolution, recovery after mount, invalidation/abort before unmount, and fail-closed recovery errors.
- The immutable configured allowlist and `BackupMountLifecycleStartupCoordinator` are implemented and host-tested. A fifth pinned TWRP patch now collects the real mounted partition snapshot after `Setup_Fstab_Partitions` and notifies the coordinator before GUI resources load; the C ABI startup hook and dedicated tests cover registration, reconciliation and unregistration. The production runtime must still construct/register the coordinator with real device-specific archive/location providers before this hook executes; validate the full startup path in an Android build.
- Keep restore, partition writes, erase, formatting and encrypted backup disabled until their separate transactional, authorization, cryptographic and hardware gates pass.

**Status:** device-independent backup/storage contracts, TWRP lifecycle hooks, allowlist resolver, adapter, startup callback bridge and coordinator are implemented; the new TWRP startup patch and expanded tests await CI, and production provider composition plus concrete filesystem integration remain open.

## Later product gates — not part of foundation completion

These must not be marked complete by foundation tests:

1. Full Android Soong build of the pinned workspace.
2. Production Recovery Bridge and service/runtime composition.
3. nashc device profile, partition map, kernel/recovery configuration and hardware adapters.
4. Recovery image packaging and artifact/hash verification.
5. First boot and validation of display, touch, keys, USB/ADB, power and storage on Realme 8 (RMX3085).
6. Read-only device discovery and capability qualification.
7. Separately authorized install/backup/restore/write/erase testing on disposable data.
8. Encryption vault design, cryptographic review and recovery-key lifecycle.
9. Licensing, provenance, security and release review.

## Current acceptance summary

| Workstream | Evidence already passed | Open gate before calling the workstream fully complete |
|---|---|---|
| Universal architecture/repository | Source structure, module/source parity, 61 host tests | Android Soong compile and generated module graph |
| Source manifests/sync | 251-project sync, 249 immutable pins, provenance checks, Repo-parser equivalence | Clean universal-only reconstruction sync |
| UI/glass dashboard | TWRP patch apply, XML, Soong declaration checks, host UI tests | Production workflow adapter/composition and Android GUI compile |
| Backup/storage | Streaming/archive/storage foundations, TWRP lifecycle patch, adapter, 61-test host suite | Production allowlist resolver, runtime registration/composition and filesystem adapters |

**Release safety statement:** no recovery image, nashc boot, restore/write capability, or release approval is implied by this foundation status.