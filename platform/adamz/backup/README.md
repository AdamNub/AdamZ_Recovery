# Adamz Backup

Backup contracts, preflight validation and a streaming backup engine for the universal recovery platform.

## Streaming backup engine 0.2

`StreamingBackupService` implements bounded-memory backup creation and content verification over injected runtime adapters:

- Reads verified logical partitions in chunks no larger than 1 MiB.
- Requires a verified device identity and current partition-catalog generation before starting.
- Consumes a one-time approval bound by the adapter to the device, catalog generation, selected partition set and destination.
- `AuthorizationBackupCreateApprovalGate` adapts partition-backup creation to `AuthorizationRegistry`. Its shared `BuildApprovalScope` binds grants to hardware identity, catalog generation, ordered unique partition selection and opaque destination. Trusted UI must register a short-lived grant only after `ITrustedUserPresenceVerifier` accepts one-time local-presence evidence. The adapter is implemented but not yet wired to a concrete recovery UI/provider composition.
- Sends each chunk through an archive transaction and a SHA-256 digest session.
- Rechecks device identity and catalog generation before atomic archive commit.
- Aborts the archive transaction on read, digest, write, or stale-catalog failure.
- Verifies stored content by streaming it back and comparing SHA-256 digests.
- Rejects malformed manifests, duplicate partition entries, wrong-device archives, and partition-size mismatches.
- Keeps restore fail-closed until an atomic, generation-checked partition writer exists.

The production Android build includes `BoringSslBackupDigestProvider`, which uses BoringSSL EVP for streaming SHA-256. Android recovery tests check standard SHA-256 known vectors. Host tests inject a deterministic fake digest; that fake is not cryptographic and is never used as a production provider.

## Verified device read adapter

`VerifiedCatalogBackupPartitionSource` connects the backup engine to the current `PartitionCatalog`, fresh mapping evidence, `PartitionMappingVerifier`, and an injected read-only region reader:

- Each snapshot is built only from mappings verified against the current hardware identity and catalog generation.
- Every read re-fetches the catalog and mapping evidence and rejects stale generations.
- Reads are split into at most 4 KiB regions to match the existing POSIX read-only block reader.
- The underlying region reader must re-open and verify the exact block-special device node and capacity; this adapter does not expose raw paths.

This is the device-independent bridge to the read-only block adapter, not proof that the nashc runtime has supplied trustworthy mapping evidence or that the full service is composed in recovery.

## Transactional partition restore orchestration

`TransactionalPartitionRestoreService` now provides the universal restore
orchestrator behind two injected contracts:

- `IBackupRestoreApprovalGate` consumes a one-time approval bound to the exact
  archive, verified hardware identity, partition-catalog generation and selected
  partition set. Backup-create approval is not accepted as restore approval.
- `ITransactionalPartitionWriter` stages writes privately and must enforce
  one exclusive transaction per physical target across service instances and
  processes. It acquires and retains the target lock from begin through confirmed
  commit/abort, revalidates verified hardware identity and catalog generation
  while holding that lock, and revalidates them atomically again at commit. It
  must atomically publish the selected set or restore the previous contents
  before reporting a failed commit; a per-service mutex or a final snapshot
  check without writer-side locked revalidation is insufficient.
- Selected archive data is SHA-256 verified before any writer transaction starts.
  The service re-reads and hashes each chunk while staging, checks device identity
  and catalog generation again before commit, and aborts on read, write, digest or
  stale-catalog failure.
- If a writer reports success with an empty or oversized transaction reference, the orchestrator does not pass that untrusted value to the destructive abort API. It reports recovery-required and preserves the writer's ambiguous state for reconciliation.
- I/O is streamed in chunks capped at 1 MiB. Corrupt selected data is rejected
  before approval is consumed or partition writes begin.

This is the universal orchestration contract and host-testable service, not a
claim that a production block-device writer exists. Restore must remain
unavailable in runtime capability discovery until a device adapter proves the
transactional writer contract for its storage topology. A raw in-place block
writer that cannot stage or roll back must not implement this interface.

## POSIX archive store

`PosixBackupArchiveStore` now provides a directory-backed archive implementation:

- Uses opaque destination/backup references resolved by an injected location provider to open directory file descriptors.
- Uses `openat`, `O_NOFOLLOW`, regular-file checks and bounded partition names; raw paths never enter the backup API.
- Writes partition chunks sequentially, checks exact offsets and sizes, and fsyncs file data and the staging directory. A partial write or failed durability sync poisons the transaction; later writes and commit are rejected until an explicit abort.
- Validates the staged directory against the manifest before publication, including exact entry membership, regular-file type, exact size, and single-link ownership. It re-reads every staged partition through no-follow descriptors and recomputes SHA-256 using the injected digest provider before publishing the manifest. It rechecks the opened staging directory's inode identity immediately before publication.
- Publishes the manifest with same-directory atomic no-replace rename, then publishes the complete staging directory with same-directory no-replace rename and parent-directory fsync. Existing entries are never overwritten; unsupported no-replace publication fails closed.
- Reads manifests and partition chunks through no-follow file descriptors with strict size/range and single-link checks. StreamingBackupService::Verify streams stored partition bytes through SHA-256 and compares each digest with the manifest.
- Converts destination, token and backup-reference provider exceptions into typed failures. A post-publication reference failure is reported as recovery-required because the archive may already be committed.
- Aborts staged transactions without following symlinks; uncertain cleanup, including destination-provider exceptions while reopening the destination, is reported as recovery-required so callers retain the transaction for retry. Transaction-registration rollback is checked and synced; unowned stages are preserved for manual reconciliation.
- Exposes conservative stale-transaction detection: active in-process stages are skipped, but any unowned `.adamz-tmp-*` stage is preserved and returns `recovery_required`. Automatic deletion is deferred until cross-process exclusion, durable transaction records and restart-recovery rules exist.

The Android build includes a BoringSSL RAND_bytes token provider. The location provider must still return trusted directory descriptors and resolve opaque backup references without accepting user-controlled paths. `StartupGatedBackupArchiveStore` now exposes mount-lifecycle entry points: `RecoverDestination` settles any retained transaction before stale staging cleanup, and `InvalidateDestination` invalidates readiness and aborts every active transaction for that destination. Writes and commits are serialized with those lifecycle transitions and fail closed after unmount.

## Explicit limitations

- A production nashc runtime composition for the catalog, mapping evidence, block reader, archive location provider, CSPRNG token provider, approval gate and clock is not yet wired. The generic `BackupRuntime` composition and TWRP initializer seam are implemented; device-specific providers must be supplied by the port.
- The pinned TWRP patch now emits mount-success and unmount-start events from `TWPartition::Mount` and `TWPartition::UnMount`, including the early-success filesystem paths. It links a small C ABI callback bridge into the recovery executable. `BackupMountLifecycleAdapter` connects that bridge to `StartupGatedBackupArchiveStore`; an `IBackupMountDestinationResolver` must map only explicitly configured TWRP mount points to opaque destination references. `ConfiguredBackupMountDestinationResolver` now provides an immutable exact-match allowlist: duplicate entries, traversal paths, malformed mount points and path-like destination IDs invalidate the entire configuration. Host tests cover registration, recovery after mount, invalidation/abort before unmount, and fail-closed behavior after recovery errors. `BackupMountLifecycleStartupCoordinator` now owns adapter registration and reconciles a caller-supplied snapshot of already-mounted allowlisted destinations before publishing readiness. If any recovery fails, it invalidates previously recovered destinations and unregisters; stopping it invalidates its reconciled destinations before unregistering. Host tests exercise full success, partial-failure rollback, invalid configuration and stop behavior. The fifth pinned TWRP patch now calls `adamz_backup_notify_recovery_startup` immediately after `Setup_Fstab_Partitions` and before GUI resources load. It passes TWRP's actual mounted-partition snapshot (`Get_Partition_List("mount")`, selected entries only); the runtime callback filters through the explicit resolver allowlist and recovers each mounted destination before reporting ready. `BackupMountLifecycleStartupCoordinator::RegisterTwrpStartupHook` installs that callback. `BackupRuntime` now owns the universal object graph: POSIX archive store, startup recovery gate, mount allowlist, lifecycle coordinator and streaming service. It accepts injected location, token, partition, digest, approval and clock providers. A device runtime registers it with `RegisterTwrpRuntimeInitializer()` before TWRP startup. The TWRP patch calls `adamz_backup_initialize_runtime()` before `Setup_Fstab_Partitions`, then sends the actual mounted-partition snapshot through the startup callback before GUI resources load. If no initializer is registered, or initialization/reconciliation fails, TWRP logs the condition and backup remains unavailable. The generic composition and bootstrap are host-tested; a concrete nashc/device provider set and device-runtime registration are still required.
- Encrypted backup remains disabled pending a reviewed Vault format, KDF, key wrapping and recovery-key design.
- No production partition-writer adapter is currently registered. The generic restore orchestrator is implemented, but restore remains unavailable until a device adapter demonstrates staging/rollback semantics, passes fault-injection tests and is validated on its target hardware. Partition erase remains a separate, explicitly authorized operation.
The partition restore orchestrator now performs manifest/selection/target-size preflight before reading archive payloads, then verifies the selected bytes before consuming approval. It serializes calls per service instance, rechecks the catalog generation before writes and commit, and converts provider/writer exceptions into typed failures. The writer contract requires a strong exception guarantee from `BeginRestore`, durable idempotent abort, atomic commit-or-rollback on returned errors, and recovery-required handling when commit throws with an unknown outcome. No production writer is supplied, so this path remains disabled.
- A passing host test does not prove recovery Soong compilation or device operation.

## Preflight

`BackupPreflightValidator` requires a verified identity and nonzero catalog generation, validates bounded opaque destinations and unique known partition selections, and calculates expected bytes with overflow checks. Restore first validates the complete catalog, manifest and selected target sizes before reading archive payloads; after byte verification it records the successful integrity precondition. Cross-device restore is not admitted.

Host tests are registered with CMake/CTest and Android recovery Soong. Build declarations are not evidence of a successful build until CI reports a passing result.


## Recursive file and folder backup orchestration

The generic `FileBackupService` now provides bounded recursive traversal for explicitly selected opaque file/directory references. It preserves relative paths and basic mode/mtime metadata, streams file bytes in bounded chunks, computes per-file SHA-256 through the existing digest-provider contract, rejects unsafe path components and duplicate paths, detects metadata changes during reads, and requires a one-time approval gate bound to the selected references and destination. Traversal limits bound depth, entries, pagination, path length, chunk size, and total bytes. Archive adapters must publish the data and manifest atomically and abort incomplete staging.

The recursive POSIX source and archive adapters, their end-to-end backup test, and the staged POSIX file-restore pipeline are now implemented. The user-facing workflow, production restore-approval adapter, Android/host CI and target-filesystem validation remain required. Restore remains disabled until those gates pass.


## POSIX recursive file source and archive adapters

The recursive file backup path now has a POSIX source adapter and a separate directory-backed archive writer:

- `PosixFileBackupSource` lists a trusted storage root and descendants using opaque references, mount-generation checks, inode identity, descriptor-relative `openat`, `O_NOFOLLOW`, and bounded `pread`. Symlinks and special files are excluded. File metadata includes mode, modification time and change time so traversal can reject files or directories that change during backup.
- `PosixFileBackupArchive` stages a separate `payload/` tree, creates directories through descriptor-relative no-follow operations, writes bounded chunks sequentially, recursively validates that the complete staged tree exactly matches the manifest, rejects special files and hard-linked payloads, re-hashes staged files through the injected SHA-256 provider, and publishes a bounded binary manifest before atomically renaming the staged backup directory without replacement.
- The same adapter now loads and validates the bounded binary manifest, serves bounded no-follow file reads, verifies every file against its SHA-256 entry, and recovers orphaned `.adamz-file-tmp-*` staging trees while skipping active transactions.
- The file archive is intentionally separate from the partition archive: arbitrary relative paths and large file/folder trees do not fit the partition archive's restricted flat partition-name manifest.

This adds concrete POSIX source, archive writer, manifest inspection/verification and interrupted-stage recovery. A new `adamz_posix_file_backup_integration_tests` target now composes the real POSIX source and archive adapters through `FileBackupService`, covering nested directories, regular and empty files, symlink exclusion, manifest inspection, content reads and archive verification. The integration test uses a deterministic fake digest strictly for test repeatability; production Android composition must inject `BoringSslBackupDigestProvider`. `FileBackupRuntime` now owns the recursive source, file archive and `FileBackupService` as a generic runtime composition. It accepts injected storage-directory/token providers, archive location/token providers, digest provider and one-time approval gate. It requires `RecoverDestination()` after each destination mount before `Create()` is admitted, and `InvalidateDestination()` before unmount; these calls serialize with active backup creation. The new lifecycle test verifies fail-closed behavior before recovery and after invalidation. `FileBackupRuntime` also implements the generic `IBackupDestinationLifecycleParticipant` contract. `BackupMountLifecycleAdapter` and `BackupMountLifecycleStartupCoordinator` can now receive this participant, dispatching the same allowlisted opaque destination on mount and unmount alongside the existing partition archive gate. If file-backup recovery fails, the partition gate is invalidated; unmount invalidates both subsystems. This provides the shared lifecycle integration seam without hardcoding device mount paths. `BackupRuntime` now accepts the optional file-backup participant and forwards it to the same startup coordinator, so the production object graph has a single mount lifecycle. The recovery bootstrap must still construct `FileBackupRuntime` with real trusted storage/archive providers and pass its lifetime-stable instance into `BackupRuntime`. Production provider wiring and Android/host CI remain required before capability enablement. The descriptor-relative staged restore pipeline is implemented; restore remains disabled until its CI, production approval adapter and target-filesystem/power-loss validation gates pass.


## POSIX file and folder restore foundations

PosixFileRestoreService implements the restore pipeline for directory trees:

- Loads and bounds the archive manifest, validates every path component, rejects traversal, non-ASCII names (until Unicode normalization is reviewed), Windows-reserved names, trailing dot/space, duplicate and ASCII case-fold collisions, and file/directory prefix conflicts. Every parent directory must be explicit in the manifest. The archive writer applies the same reserved-name/ASCII policy, so it fails the backup transaction rather than creating an archive that this restore implementation cannot safely extract.
- Verifies the archive before consuming a one-time approval. The approval contract is bound to the backup reference, canonical SHA-256 manifest fingerprint, target opaque reference, exact target mount generation, new directory name, and ordered selection.
- Re-hashes every streamed file while writing, so data changed after the initial archive verification is rejected before publication.
- Uses a trusted target directory descriptor and retains its broker lease for the full restore. It takes a non-blocking advisory flock on the already-open target directory inode (not a replaceable lock file). This serializes cooperating restore processes only; it is not a security boundary against other writers. The enablement policy must establish exclusive target-directory control and filesystem readiness, otherwise restore must remain disabled. The POSIX extractor independently rejects target roots with group- or world-write permission before consuming approval or creating staging; the recovery port must still ensure exclusive control against other privileged processes. If the target filesystem does not support directory-inode flock, restore fails closed.
- Obtains a dedicated staging-directory descriptor from IFileRestoreStagingProvider. The service independently verifies that it is a distinct directory inode on the same filesystem as the target root, owned by the service UID, mode 0700, and leased for the operation; the provider must attest that the namespace is private from untrusted writers. All extraction and stale-stage reconciliation occur in that namespace. Publication uses descriptor-relative renameat2(RENAME_NOREPLACE) from the private staging directory into the target root, eliminating the former user-visible target-root staging-name substitution window. The provider is a security boundary: mode 0700 does not isolate hostile processes sharing the same UID, so those processes must be within the trusted computing base or isolated by the platform. Directory-inode flock only coordinates cooperating restorers; the enablement policy must still establish exclusive target control. The generic POSIX provider is now available and is used by FileBackupRuntime when no platform override is injected. It reserves a hidden `.adamz-restore-private` directory beneath the already-open target root, requires that namespace to be owned by the recovery service and mode 0700, and refuses group/world-writable target roots. The target root and private namespace are on the same mounted filesystem by construction; cross-mount rename failures still fail closed. Same-UID privileged recovery processes remain trusted code, not adversaries isolated by filesystem mode bits. The production enablement policy must still qualify the actual filesystem and the recovery process trust boundary.
- Applies only a metadata whitelist: permission bits masked to 0777 and modification time. Because the archive format does not retain source ownership, restored files/directories are assigned the target root directory's uid/gid; the published top-level container remains private (0700). Setuid/setgid/sticky bits, ACLs, xattrs, capabilities, and change time are not restored. The target mount must expose an appropriate owner/group for the intended user.
- Syncs staged files/directories, then publishes the completed tree using renameat2(RENAME_NOREPLACE). Existing targets are never overwritten. The original staging descriptor remains open across publication; ownership and mode are applied through that descriptor, and the published name is revalidated against the same inode before success. If owner mapping or the filesystem/kernel's atomic no-replace rename is unsupported, restore returns recovery-required; the already-published tree is complete and remains private, never partially extracted. The enablement policy must preflight these filesystem semantics.
- On errors, cleanup and stale-stage scans are descriptor-relative and confined to the provider-verified private namespace. The opened staging inode and its namespace entry are revalidated before cleanup; bounded no-follow traversal refuses special files and ambiguous replacements. A crash or exception that leaves a stale stage is never auto-deleted: a name prefix, owner UID and private mode do not establish transaction ownership. Restore returns recovery-required and preserves all stale stages until a durable transaction journal and restart-recovery protocol exist.
- Backup and target opaque references are accepted up to the shared 1024-byte platform bound (the separate one-time authorization token remains capped at 512 bytes). Restore converts unexpected provider/allocation exceptions into typed errors and tracks whether staging, stale recovery, or publication may need follow-up; it reports recovery-required rather than hiding an interrupted operation. Directory scans open independent streams with `openat(".")`, avoiding shared directory offsets from `dup()`.

FileBackupRuntime exposes restore only when a non-null IFileRestoreApprovalGate and a separate IFileRestoreEnablementPolicy are injected. It uses its owned generic PosixFileRestoreStagingProvider by default, or a platform-supplied IFileRestoreStagingProvider override. The enablement policy must validate the actual recovery trust boundary and filesystem before returning true; the default provider alone never enables restore. The enablement policy receives the exact backup reference and canonical manifest fingerprint as well as the backup-origin destination and target location/reference/generation. It must affirm provenance and filesystem readiness only after CI, production adapter and filesystem validation are complete. The current archive format does not authenticate its manifest; the policy must not claim signed provenance until an authenticated-manifest format is implemented. Without either dependency—or when the policy denies the target—the runtime returns kUnsupportedCapability. An approval gate alone never enables restore; no UI or service capability should advertise restore as enabled.

The universal AuthorizationFileRestoreApprovalGate adapts IFileRestoreApprovalGate to AuthorizationRegistry. A separate IFileRestoreEnablementPolicy prevents the presence of an approval gate or implementation alone from enabling the feature. Its BuildApprovalScope helper is shared by the trusted UI when registering a grant, and ComputeFileRestoreManifestFingerprint supplies the exact canonical manifest fingerprint. The trusted UI must register a short-lived grant only after ITrustedUserPresenceVerifier accepts local user-presence evidence. The target location must be registered by the trusted mount broker with the exact generation. The runtime also resolves the backup reference back to its own destination reference and requires that exact destination to be lifecycle-ready; an unrelated mounted volume cannot satisfy the readiness check. The generic core cannot prove that an adapter is honest or that a filesystem honors durable flush semantics.

Remaining before enablement: Android Soong and host CI must pass; fault-injection and filesystem-specific behavior must be validated; the production recovery port must supply and test the approval gate; the actual target filesystem must demonstrate renameat2(RENAME_NOREPLACE) and power-loss behavior. File restore remains disabled by default. Archive SHA-256 checks detect accidental or post-approval content changes relative to the manifest; they do not authenticate the manifest or prove archive origin. Encryption/authentication remains deferred.

## Deferred capability register — do not expose until enabled gates pass

This register is intentionally retained in the repository so deferred work is not lost between implementation sessions. A contract, UI control or orchestration class is not sufficient reason to advertise a capability as available. Runtime capability discovery must fail closed unless the required production adapter is registered and validated.

| Capability | Current status | Required gate before enabling |
|---|---|---|
| File/folder backup creation | POSIX source/archive, production runtime composition and end-to-end host tests implemented; device provider integration and latest CI pending | Supply a verified source location and mount source, BoringSSL CSPRNG/SHA-256 providers, one-time approval gate; validate the concrete recovery bootstrap and target hardware |
| File/folder restore/extraction | POSIX extractor, strict manifest/path validation, per-file digest recheck, approval binding, and private same-filesystem staging-provider contract are implemented; host test providers exercise the contract, but generic POSIX private-staging provider and test coverage exist, but durable transaction journaling/startup recovery and target-filesystem qualification remain incomplete; still disabled | Pass host and Android CI; implement and qualify the production staging provider and trusted user-presence approval gate; validate target mount identity and cross-directory `renameat2(RENAME_NOREPLACE)` on each supported filesystem; implement durable transaction journal/startup recovery and fault-injection/power-loss tests; validate target hardware; authenticate manifests before claiming provenance |
| Partition restore | Disabled; orchestration only | Production transactional writer with proven staging and rollback for the target storage topology; revalidate hardware identity/catalog generation; fault-injection and power-loss tests; CI and target-hardware validation |
| Encrypted backups | Disabled | Reviewed format using vetted BoringSSL AEAD and KDF; unique nonces; authenticated manifest/metadata; secure key derivation, wrapping, recovery and zeroization design; independent crypto review and test vectors. Never implement custom cryptography |
| Backup management (list/inspect/verify/delete/retention) | Partial; file archive inspect/verify exist, full lifecycle is not complete | Trusted destination registry; safe archive enumeration; explicit authorization for deletion; no-follow recursive deletion; retention policy, free-space checks, interruption recovery and lifecycle tests |
| Internal / SD card / USB OTG destinations | Adapter contracts exist; production destination coverage incomplete | Generic storage-provider registration with mount-generation checks, destination identity, capacity/free-space preflight, safe unmount handling and per-provider integration tests |
| File copy, move and delete | Not enabled by the read-only storage provider | Dedicated write-capable adapter with descriptor-relative no-follow semantics, atomic staging where possible, exact-target approval and destructive-operation tests |
| User-facing backup workflow | Not complete | Destination picker, default internal destination, free-space warning, warning that userdata formatting may erase internal backups, progress/cancel/recovery UX, and runtime capability gating |

### Completion and enablement rules

- Track each capability separately as **implemented**, **tested**, **runtime-integrated**, **enabled**, or **deferred**. Never collapse these states into a single “done”.
- Keep unsupported actions hidden or disabled in UI and unavailable through service APIs; do not merely rely on UI hiding.
- A passing host test does not establish Android Soong build success, recovery runtime integration or hardware safety. Require the applicable CI jobs and device validation before enabling destructive or restore capabilities.
- Keep the core device-independent. Hardware-specific behavior belongs only in device profiles, capability interfaces and isolated adapters; the first target must not hardcode assumptions into universal backup services.


## Registered backup archive location provider 0.1

`RegisteredBackupArchiveLocationProvider` connects the POSIX archive implementations to the trusted storage directory broker without introducing filesystem paths into backup APIs:

- The mount adapter creates an opaque destination reference from a registered `StorageLocation` and its exact mount generation.
- Destination references encode the provider/location identifiers and generation; backup references additionally bind one validated archive directory name.
- Destination and backup references share a 1024-byte platform-wide bound, matching the maximum encoded provider/location identifiers and archive name; transaction tokens remain separately bounded to 512 bytes. Every lifecycle, archive and service layer uses the same reference limit.
- Every open resolves the opaque location through `IStorageDirectoryProvider` and rejects a mount-generation mismatch, so references from a previous mount cannot silently resolve against a replacement volume.
- Backup directories are opened relative to the registered root with `openat(O_DIRECTORY | O_NOFOLLOW)`; symlinks, traversal components, malformed references and wrong reference types are rejected.
- The provider returns owned descriptors and never accepts or exposes raw paths.

The host test covers opaque identifier encoding, destination/backup reference separation, archive directory traversal, symlink rejection and stale-reference rejection after remount. This provider is an adapter, not a mount manager or trust authority: the device/recovery mount adapter must verify volume identity and mount state before registering the directory descriptor. It must unregister and invalidate active operations before unmount. The broker tracks leases on its returned handles; its Quiesce operation prevents new opens and waits for all tracked handles to be released. Raw descriptors handed out through legacy integer-only compatibility methods do not carry a lease; production archive code uses the leased handle APIs.

The production recovery initializer still needs to supply the device-specific verified mount source, partition source, production one-time approval gates and clock. The universal BackupProductionRuntime composes the shared registered storage broker, archive location provider, registered mount lifecycle, FileBackupRuntime and BackupRuntime; it registers one TWRP runtime initializer and uses one lifecycle coordinator for both partition and file-backup admission. The recovery port must retain every injected adapter for the full runtime lifetime.

Shutdown is now observable and retryable: BackupProductionRuntime::Stop(), BackupRuntime::Stop(), BackupMountLifecycleStartupCoordinator::Stop() and BackupMountLifecycleAdapter::Shutdown() return false while any mounted destination cannot be safely quiesced, drained or released. A false result means the owner must keep the runtime and all injected dependencies alive and retry; it must not destroy the object graph or permit the corresponding physical unmount. The mount callback guard remains registered after a failed shutdown, rejects new mount admission, and continues to refuse unmount until the drain succeeds. Only after every destination is released are callbacks unregistered. Destruction is valid only after successful Stop(); if a mount remains pinned at destruction, the adapter fails closed rather than leaving a dangling C callback context. The explicit successful Stop() contract is mandatory.

File backup remains unavailable until the concrete device adapters and trusted approval providers are integrated and the full validation gates pass.


- Mount teardown retries now remember each completed participant/archive invalidation stage. If transaction abort or a later drain fails, retry resumes from the unfinished stage rather than calling an already-completed participant teardown twice. A successful invalidation result must explicitly confirm completion.
- Mount destination identifiers are validated at resolver and verified-registration boundaries. The canonical `adb-dest-v1/<provider-hex>/<location-hex>/<generation>` token is parsed as an opaque versioned reference; it is never interpreted as a filesystem path. Malformed partial registrations are drained/released without forwarding their identifier to archive or participant consumers.

The production object graph accepts an optional platform `IStorageMountIdentityVerifier` and passes it into the owned registered-directory broker. Device adapters that provide restart-stable filesystem identity evidence must inject a qualified verifier and keep it alive for the full `BackupProductionRuntime` lifetime. Without a verifier, the broker rejects non-empty persistent identity evidence; it does not silently trust caller-supplied device/inode values. The verified-mount source remains responsible for proving that its root descriptor belongs to the exact mounted filesystem.

## Verified mount registration and descriptor quiescence

The mount lifecycle now has a universal production registration path:

- IBackupVerifiedMountSource is the device-adapter boundary. It may return a directory descriptor only after verifying that it is the root of the exact requested mounted filesystem, together with an opaque StorageLocation and a nonzero, strictly increasing mount generation.
- RegisteredBackupMountLifecycle registers that descriptor with RegisteredStorageDirectoryProvider, then creates a destination reference bound to the same generation through RegisteredBackupArchiveLocationProvider. It never converts a TWRP mount path into a storage path.
- Before unmount, the verified source first stops admitting new device/source operations and drains its own users. Exceptions from source quiescence or broker drain/release are converted to typed fail-closed errors; the registration remains retained for retry. The lifecycle adapter then invalidates file-backup admission and aborts active partition archive transactions while the broker is still able to open descriptors for cleanup.
- If broker registration fails after the device source has acquired/reopened its operation gate, the lifecycle immediately attempts source quiescence. If that cannot be confirmed, it retains a source-only pending registration that can be retried without pretending a broker entry exists. If opaque destination-reference creation fails after broker registration, source quiescence happens before broker rollback; uncertain rollback retains the broker-ownership bit so normal unmount retry drains and unregisters the real entry. Lifecycle cleanup state is reserved before calling the source acquisition boundary. Device adapters must make acquisition exception-safe and provide mount-point-based quiescence even when a returned identity fails validation.
- Only after archive and participant cleanup succeeds does the broker block new opens and wait for every outstanding StorageDirectoryHandle lease to be released. PosixBackupArchiveStore and PosixFileBackupArchive retain those leases for the full lifetime of every opened archive descriptor.
- The broker registration is released last. If source quiescence, transaction cleanup, descriptor drain or invalidation fails, the adapter retains the registration and reports failure. The TWRP patch now aborts the unmount when the lifecycle callback reports failure.
- C ABI callback contexts are protected by active callback leases. Callback functions run without registry mutexes held; unregister waits for active calls to drain. Adapter mount/unmount transitions are serialized.

The host tests cover callback/unregister races, deferred self-unregistration, concurrent unregister waiters, mismatched-owner rejection, broker quiescence while handles are outstanding, rejection of new opens during quiescence, generation-bound mount registration, stale-reference rejection, and refusing unmount after a failed drain. Archive `Begin` now has an explicit transaction contract: returned failure must leave no transaction; a thrown call, invalid reference, or reused active reference closes destination admission and requires startup reconciliation. Ambiguous identifiers are never sent to the destructive abort API. A thrown write or commit also closes destination admission because partial-write or publication state may be unknown. The runtime abort API accepts only transaction IDs it issued; a failed, negative or throwing abort closes admission and retains the transaction for startup reconciliation. The C callback unregister functions return 1 only after full detachment, 2 when self-unregistration is deferred until the callback lease returns, and 0 when detachment cannot be confirmed. Owners must retain callback context and retry shutdown after a 2 or 0 result; concurrent unregister waiters prevent a replacement context from registering before all waiters observe detachment.

**Remaining production boundary:** the generic verified-mount lifecycle is implemented, but the device port must still provide IBackupVerifiedMountSource using authoritative mount/device identity evidence. Its QuiesceVerifiedMount implementation must actually stop new device-level operations and wait for outstanding users; the generic core cannot infer mount identity from a path. The runtime must be constructed with RegisteredBackupMountLifecycle and the same RegisteredStorageDirectoryProvider used by the archive and file-storage providers. No device capability should be enabled until that concrete adapter is integrated and validated on target hardware.


`BackupProductionRuntime` now composes the shared `RegisteredStorageDirectoryProvider`, `RegisteredBackupArchiveLocationProvider`, `RegisteredBackupMountLifecycle`, `FileBackupRuntime` and `BackupRuntime` into one lifetime-safe object graph. It injects the same trusted directory broker into file and partition archive paths, registers one TWRP runtime initializer, and supplies the verified mount lifecycle as the single mount gate. Recovery ports provide the actual `IBackupVerifiedMountSource`, partition source, one-time approval gates, clock, and production digest/token providers (BoringSSL implementations are already available in the Android build). All injected objects must outlive the composition. The generic composition and integration test are registered in both CMake and Soong; actual device identity verification and target-hardware validation remain port responsibilities.


### Exception-safe archive directory enumeration

Directory streams in the partition archive store, file-backup archive validation/removal/recovery, and file-restore cleanup/recovery use independent `openat(".")` descriptors and are owned by non-copyable scoped wrappers. Early returns and C++ exceptions close the DIR stream (and its owned descriptor) automatically, including recursive payload validation and cleanup paths. This is resource-lifetime hardening only: uncertain or unowned staging trees continue to be preserved, and no new recovery deletion behavior is enabled.
