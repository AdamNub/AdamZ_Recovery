# Adamz Recovery — Foundation Completion Gates

**Status date:** 2027-01-02  
**Scope:** universal, device-independent foundations only. This document does not certify a bootable recovery or a supported device.

## Completion rule

**Evidence scope:** the 118-test CI runs referenced below are historical `main`-branch baseline evidence. The current `audit-remediation` branch changes have not yet been built or tested; they must pass the staged validation chain before their status changes.

A foundation workstream is complete only when its source, host-build integration, automated tests, and evidence agree. A design document or a green host test alone is not enough. Android Soong compilation, generated Android module-graph verification, image packaging, and hardware validation are later product/build gates and are intentionally deferred until the four foundations are complete.

## 1. Universal architecture and repository

### Implemented evidence
- Modular Adamz source tree with public headers and implementation units for core coordination, security, workflows, UI, storage, backup, install/update, networking, remote sessions, customization, plugins, developer tooling, and device-framework abstractions.
- Canonical `libadamz_core` Soong module and CMake host build source parity.
- Validator checks module uniqueness, source existence, CMake/Soong source parity, and required Soong test declarations.
- Host CI passed **118 tests** in run `52539595266`, including the startup coordinator, dependency-injected backup runtime, runtime-initializer registry, and read-only POSIX storage provider. The latest host validation including the TWRP runtime bootstrap and UI runtime binding passed under run `52541047647`.

### Remaining foundation work
- Run a real Android Soong compile against the pinned Android/TWRP workspace; declaration validation is not compilation.
- Resolve any Android-only compiler/linker issues discovered by that build.
- Verify the recovery-side dependency boundary and final module graph from generated Soong metadata.

**Status:** source architecture and host validation are implemented. Android Soong compilation and generated module-graph verification are deferred to the later product/build gates; they do not block foundation completion.

## 2. Source manifests and synchronization

### Completed evidence
- The current universal lock contains **253 platform projects**, each pinned to a full immutable 40-character SHA.
- The resolved source snapshot accounts for **255 projects**: 253 universal platform projects plus two explicitly excluded nashc reference projects.
- GitHub Actions run [52749231669](https://github.com/AdamNub/AdamZ_Recovery/actions/runs/52749231669) completed a clean universal-only Repo sync on 2026-12-30.
- The run generated and parsed the immutable overlay, synchronized all pinned projects, captured the resolved manifest, and verified that every checkout HEAD matched its resolved revision: **253/253 passed**.
- The two nashc-specific reference repositories remain outside the universal lock and are recorded separately under `reference/`.
- The latest manifest validation run [52749231752](https://github.com/AdamNub/AdamZ_Recovery/actions/runs/52749231752) passed on the same commit.
- The source-sync evidence artifact is [adamz-universal-platform-source-evidence](https://github.com/AdamNub/AdamZ_Recovery/actions/runs/52749231669/artifacts/18242175229).

### Foundation completion decision
- The lock generator, immutable SHA checks, project/path uniqueness checks, device-reference exclusion checks, and Repo overlay equivalence checks pass.
- A fresh universal-only workspace was synchronized from the current lock and all 253 resolved checkout revisions matched.
- Source-manifest and source-synchronization foundation criteria are therefore **complete**.
- Release approval remains separate: `release_lock_complete` stays false until licensing, provenance, full build, image and device-release reviews are complete.

**Status:** Complete within foundation scope. This does not mean Android compilation, recovery image generation, device integration or hardware validation has passed.

## 3. UI and Liquid Glass dashboard

### Implemented evidence
- Adamz glass renderer, minui canvas adapter, panel factory, dashboard, navigation/workflow presentation and theme foundations exist in the platform tree.
- TWRP integration patches are pinned to the selected upstream base and have passed patch-application and XML validation.
- The Soong UI adapter declaration is consolidated; source validation checks its sources, include paths, core/minui dependencies, and patched GUI linkage.
- `CoreWorkflowSubmissionDispatcher` connects validated Adamz workflow submissions to `WorkflowSubmissionAdapter` and `RecoveryWorkflowCoordinator`; `CoreWorkflowRuntime` composes the dashboard submission path, and `TwrpWorkflowRuntimeBinding` supplies a scoped TWRP binding. This generic seam does not yet authorize native TWRP flash, wipe, nandroid or fix-contexts actions: the integration patch now blocks those native mutating actions until exact operation context, production Core authorization and runtime binding are qualified. Host tests cover capability and risk downgrade rejection and the composed Adamz submission path.
- Host UI renderer/workflow tests are part of the passing host suite.

### Remaining foundation work
- Compile the patched TWRP GUI module together with the Adamz UI library and all declared Android test modules; verify the generated Soong module graph and static-link integration.
- Prove navigation/action dispatch against the patched TWRP GUI in an Android Soong build.
- Validate rendering, touch, scaling, and lifecycle on a real recovery display; visual host tests cannot establish hardware behavior.

**Status:** UI framework, generic runtime composition and TWRP binding seam are implemented and host-tested. Native destructive TWRP actions are blocked pending production Core mediation. Device providers and real-display validation remain later integration work; Android Soong linkage is deferred to the final build gate.

## 4. Backup and storage foundations

### Implemented evidence
- Streaming backup service uses bounded chunks, verified device/catalog generation, scoped one-time approval, archive transactions, SHA-256 digest sessions, revalidation before commit, and read-back verification.
- POSIX archive store uses opaque references, descriptor-relative no-follow access, bounded manifests, staged writes, fsync and atomic publication, plus guarded stale-transaction cleanup.
- `BackupArchiveStartupRecovery` and `StartupGatedBackupArchiveStore` gate archive creation until stale staging cleanup succeeds for the current mount. The gated store now tracks active transactions, serializes begin/write/commit with mount invalidation, aborts active transactions on unmount, and rejects writes/commits after readiness is revoked.
- Verified catalog backup source rechecks catalog/mapping evidence and limits reads to bounded regions.
- Storage foundation includes provider registries, opaque-ID file facade, paginated listing/metadata, mount-state monitor, filesystem-provider compatibility checks, a read-only management facade and a POSIX directory provider with CSPRNG entry tokens, no-follow symlink exclusion, bounded pagination and mount-generation invalidation.
- Host tests cover backup preflight, streaming service, archive store, digest/token providers, startup recovery gating, storage registry, file facade, mount monitor, filesystem management and the POSIX read-only directory provider. The latter enforces bounded pagination, symlink/special-file exclusion, opaque token scoping, mount-generation invalidation and read-only mutation denial.

### Remaining foundation work
- Compile the Core library, backup/storage Android test modules and patched TWRP GUI integration in the pinned Android workspace; verify the C ABI bootstrap and lifecycle bridge are linked exactly once.
- Add concrete filesystem adapters only after filesystem-specific safety review and tests.
- The pinned TWRP patch now emits mount-success and unmount-start events from the relevant `TWPartition::Mount` and `TWPartition::UnMount` paths. A small C ABI bridge and `BackupMountLifecycleAdapter` connect those events to `StartupGatedBackupArchiveStore`; host tests cover registration, opaque destination resolution, recovery after mount, invalidation/abort before unmount, and fail-closed recovery errors.
- The immutable configured allowlist and `BackupMountLifecycleStartupCoordinator` are implemented and host-tested. `BackupRuntime` composes the archive store, recovery gate, lifecycle coordinator and streaming service from injected providers. The C ABI runtime-initializer registry is called by TWRP before `Setup_Fstab_Partitions`; the fifth TWRP patch then collects the real mounted-partition snapshot and reconciles it before GUI resources load. Host tests cover initializer registration, startup reconciliation and unregistration. A concrete device runtime must still supply trusted providers and register its `BackupRuntime` before TWRP startup.
- Keep restore, partition writes, erase, formatting and encrypted backup disabled until their separate transactional, authorization, cryptographic and hardware gates pass.

**Status:** device-independent backup/storage contracts, generic runtime composition, TWRP runtime/bootstrap/lifecycle hooks, allowlist resolver, adapter, and read-only POSIX directory provider are implemented and host-tested. Android Soong compilation is deferred to the later product/build gate; concrete device mount/location/partition/approval providers and any mutating or content-read filesystem adapters remain separate integration work.

## Later product gates — not part of foundation completion

These must not be marked complete by foundation tests:

1. Full Android Soong build of the pinned workspace.
2. Production Recovery Bridge backend and device runtime composition, including concrete TWRP form-input, scoped-approval, submission-observer, storage-location, device-catalog, mapping-evidence, block-reader, approval and clock providers.
3. nashc device profile, partition map, kernel/recovery configuration and hardware adapters.
4. Recovery image packaging and artifact/hash verification.
5. First boot and validation of display, touch, keys, USB/ADB, power and storage on Realme 8 (RMX3085).
6. Read-only device discovery and capability qualification, including device mount-generation provider integration and filesystem content-read support.
7. Filesystem content-read, copy/move/delete/write adapters and separately authorized install/backup/restore/write/erase testing on disposable data.
8. Encryption vault design, cryptographic review and recovery-key lifecycle.
9. Licensing, provenance, security and release review.

## Current acceptance summary

| Workstream | Evidence already passed | Open gate before calling the workstream fully complete |
|---|---|---|
| Universal architecture/repository | Source structure, module/source parity, 118 host tests | Complete host-level architecture and dependency-boundary tests; Soong is deferred to the later product/build gate |
| Source manifests/sync | 253-project clean sync, immutable pins, provenance checks, Repo-parser equivalence | Provenance/release review only; foundation sync gate is complete |
| UI/glass dashboard | TWRP patch apply, XML, Core runtime composition/binding, host UI tests | Complete remaining device-independent UI tests; Android Soong linkage is deferred to the later product/build gate |
| Backup/storage | Streaming/archive/storage foundations, TWRP lifecycle/bootstrap patch, runtime composition, read-only POSIX provider, 118-test host suite | Complete remaining device-independent safety/failure-path tests; Android Soong linkage is deferred to the later product/build gate |

**Release safety statement:** no recovery image, nashc boot, restore/write capability, or release approval is implied by this foundation status. See [Deferred capabilities and enablement gates](deferred-capabilities.md); native TWRP mutating actions remain blocked until Core authorization and production runtime qualification are complete.