# Adamz Storage 0.1

The storage module defines opaque storage locations and entries, paginated listing, metadata lookup and provider-delegated copy/delete contracts.

## Provider registry baseline

`StorageProviderRegistry` provides thread-safe provider registration, metadata discovery, resolution by provider ID and unregister. It rejects duplicate/empty IDs, empty display names, providers with no advertised operations, and read-only providers that claim write/delete support.

The registry is non-owning: each provider object must outlive its registration. Callers must not retain a resolved provider pointer beyond the provider's lifetime or race provider destruction with calls.

## Safety boundary

The registry does not mount filesystems, access block devices, resolve raw paths, perform file I/O or authorize writes. Provider capability flags are descriptive, not proof of safety. Copy/delete remain provider contracts and must be gated by the platform's operation coordinator and authorization policy before a production provider implements them.

Opaque IDs must be generated and validated by concrete providers; they must never be interpreted as user-controlled filesystem paths. A future filesystem provider needs traversal/symlink defenses, mount-state checks, bounded I/O, atomic replacement rules, and explicit handling of special files.

## Read-only file engine 0.1

`StorageFileEngine` is a validation facade over an injected `IStorageService`. It provides paginated listing and metadata lookup while enforcing configurable page, identifier and display-name limits. It rejects malformed entry names (including traversal separators and control characters), oversized provider responses, invalid pagination tokens, and metadata whose returned opaque ID does not match the requested ID.

The facade deliberately treats location and entry IDs as opaque tokens: it does not interpret them as paths. The fixture test demonstrates that a token containing path-like text is passed as an opaque identifier rather than resolved locally.

This is not a filesystem implementation. It does not mount volumes, follow symlinks, read/write file contents, copy, delete, or access block devices. Provider implementations remain responsible for safe pagination, identity mapping, mount-state checks and filesystem-specific defenses. Mutating operations must be orchestrated and authorized separately.

## Mount state monitor 0.1

`MountStateMonitor` stores thread-safe, provider-reported snapshots for mounted storage locations. Snapshots describe unknown, unmounted, read-only, read-write, busy and error states; filesystem type; health; capacity; observation time; and a bounded diagnostic code. Updates reject incomplete or contradictory capacity data, stale observations, and attempts to reassign an existing mount ID to a different opaque storage location.

The monitor is a state cache, not a mount manager or source of hardware truth. It does not call mount/umount, inspect kernel mount tables, probe filesystems, or guarantee that a previously observed state remains current. Callers must treat snapshots as time-bounded observations and revalidate immediately before sensitive operations. The monitor does not authorize writes.

## Filesystem provider framework 0.1

`FilesystemProviderRegistry` registers non-owning filesystem adapters by provider ID and filesystem type, advertises supported operations, resolves a compatible provider, and validates a provider-reported mount snapshot before an operation is handed to a concrete adapter. The initial operation set distinguishes listing, metadata, reading, writing and formatting. Mutating file operations require a read-write mount at this validation boundary; formatting is explicitly denied by this interface.

The registry is a capability/compatibility gate, not an authorization system. Its advertised capabilities are declarations, not proof that an implementation is safe. The caller must still use the operation coordinator, current device/mount identity checks and scoped authorization for mutations. Registered provider objects must outlive their registrations; concurrent destruction while in use is unsupported.

No ext4, F2FS, FAT/exFAT or other concrete filesystem adapter is included yet. This framework does not mount, format, modify, or read actual filesystems. Filesystem-specific adapters require independent security review, traversal/symlink protections, bounded I/O, crash-safe writes and host/device tests before being marked supported.


## Read-only mount and filesystem management 0.1

`FilesystemManagementService` composes the mount-state monitor and filesystem-provider registry. It exposes a sanitized mount report with filesystem/provider metadata and capacity while omitting opaque storage-location identifiers. Read operations (list, metadata and file read) are admitted only when the provider matches the observed filesystem type and the mount snapshot reports read-only state. Write, delete and format requests are denied at this facade.

This remains a validation facade, not a mount manager or filesystem implementation. It performs no mount/umount syscalls, kernel mount-table reads, filesystem probing or file I/O. The monitor is a provider-reported, time-bounded cache; a production adapter must obtain fresh mount identity/state and revalidate immediately before access. The host fixture tests provider mismatch, read-only admission, read-write/unmounted rejection and mutation denial.


## POSIX read-only directory provider 0.1

`PosixReadOnlyStorageProvider` implements the browse/metadata portion of `IStorageService` over a trusted directory-descriptor provider:

- The injected `IStorageDirectoryProvider` returns an already-open directory descriptor and a nonzero mount generation for an opaque storage-location ID. It must revalidate the current mount identity/state on every open; no raw path is accepted by the storage API.
- Directory enumeration is bounded, sorted and paginated. Only regular files and directories are exposed; symlinks and special files are excluded using `fstatat(..., AT_SYMLINK_NOFOLLOW)`.
- Entry and page IDs are process-local CSPRNG-backed opaque tokens. They are bound to the location and mount generation, rejected after a generation change, and rotated when a fresh listing starts.
- Metadata is read-only. The provider always denies copy and delete. It does not read file contents, write files, mount/unmount filesystems or format volumes.
- A trusted directory provider must return a fresh descriptor with a generation that changes across mount/unmount. Host tests cover pagination, symlink exclusion, location isolation, stale-generation rejection, token rotation and mutation denial.


## Bounded POSIX content reads 0.2

The storage service now has an optional bounded `Read` capability. Providers
that do not implement it return `kUnsupportedCapability` by default, preserving
fail-closed behavior for existing adapters.

`PosixReadOnlyStorageProvider` implements range reads for opaque entry IDs:

- Revalidates the location through the trusted directory provider and checks
  the entry token's mount generation before opening content.
- Opens entries relative to the trusted directory descriptor with
  `openat(O_NOFOLLOW)`; only regular files can be read.
- Reads at most 1 MiB per call, supports explicit offsets, and rejects
  out-of-range offsets, directories, symlinks and stale mount references.
- Binds opaque entry references to the device/inode identity observed during
  listing, rejecting same-name file replacement before metadata or content access.
- Checks file identity, size and nanosecond mtime/ctime before and after reads
  to detect concurrent replacement or modification.
- Never writes, truncates, copies, deletes, mounts or formats storage.

`StorageFileEngine::ReadRange` validates the opaque ID, fresh metadata,
readable regular-file state, caller byte limit and returned byte count before
returning content. A content-read provider must still enforce its own
authorization and mount identity policy; this generic read-only interface
does not grant write access.

The content-read implementation is host-tested for exact reads, offset reads,
oversized request rejection and directory rejection. It is a safe read-only
primitive, not yet a complete file manager: directory creation, writes,
copy/move/delete, filesystem adapters and mount/unmount integration remain
separate capabilities.


This is a concrete read-only directory adapter, not a complete filesystem implementation. Content reads, writes, copy/move/delete, filesystem-specific semantics and device mount-provider integration remain separate reviewed capabilities.


## Registered POSIX storage directory broker 0.1

`RegisteredStorageDirectoryProvider` is a concrete descriptor broker for trusted recovery mount adapters. A mount adapter opens a directory using its own mount policy, then registers that already-open descriptor against an opaque `StorageLocation` and a nonzero mount generation. The broker retains a close-on-exec duplicate and returns a fresh owned duplicate on each open; it never accepts or resolves filesystem paths. Optional `StorageMountIdentity` evidence supplied by the verified platform mount source is carried through unchanged only after an injected `IStorageMountIdentityVerifier` accepts it against the exact root descriptor. The verifier is a platform trust boundary; the generic broker does not derive filesystem identity or prove restart stability itself. When omitted, persistent identity remains unknown.

Unregistration closes the retained descriptor and makes future opens fail closed. A location cannot be registered twice concurrently, and every remount must use a strictly newer generation, preventing old opaque source references from becoming valid again after a remount. Callers must still invalidate active backup operations before unmount and must register only directories whose mount identity and access policy they have independently verified.

This adapter is generic infrastructure, not a mount manager: it does not mount volumes, inspect kernel mount tables, decide whether a volume is trusted, or revoke descriptors already returned to callers. It also leaves `StorageDirectoryHandle::mount_identity` unknown; its process-local generation is not persistent filesystem identity and must never be used to recover a transaction after restart. A separately reviewed platform mount adapter must supply qualified, re-establishable filesystem/root evidence before any crash-recovery feature can rely on it. The host tests cover descriptor type validation, duplicate registration, CLOEXEC ownership, unregistration, generation monotonicity and the default-unknown persistent identity behavior.


### Retryable directory unregister

A timed-out `Unregister` leaves the registration present but permanently closed to new opens. The caller must retain the provider and mount dependencies, release outstanding handle leases, and retry unregister; the retained descriptor is closed only after the final lease drains. This prevents a timeout from silently reopening a mount or discarding a live registration.


Opaque token provider exceptions are converted to typed internal errors rather than escaping the storage service boundary. Temporary directory scan descriptors are duplicated with close-on-exec semantics.


### Atomic pagination reference publication

The POSIX read-only provider now builds replacement entry/page-token maps before publishing a page. A cache allocation failure or token collision leaves the previous live cache unchanged. A fresh listing invalidates older references for that location only when the replacement page has been fully prepared and can be committed atomically. This is an in-process cache guarantee; it does not make opaque references persistent across process restart.


### Exception-safe storage metadata and reads

Directory-provider exceptions are converted to typed internal failures at the POSIX provider boundary. Metadata lookup and bounded reads also contain allocation and provider exceptions. Open directory and file descriptors are held by scoped owners so early returns and exceptions close them; the directory handle's operation-lifetime lease remains alive for the duration of the operation. Reads continue to use no-follow, nonblocking file opens and verify file identity and version before returning bytes. These guarantees are covered by injected directory-provider exception tests; platform-specific mount behavior still requires adapter qualification.


### Pagination refresh race protection

Continuation-page preparation may overlap a fresh first-page listing. Before publishing a prepared continuation page, the provider now rechecks under the cache mutex that the exact source page token is still present and still bound to the same location, mount generation and continuation name. If a concurrent refresh invalidated it, the delayed request returns a precondition failure and publishes no stale entry or page references. The entire listing boundary also converts unexpected allocation/library exceptions into a typed internal error. A deterministic blocked-token concurrency test exercises refresh during continuation preparation; the test target links the platform thread library explicitly.


### Storage broker lease ownership

The registered directory broker stores its mutex, registration maps and drain condition
in shared internal state. Each returned operation lease retains that state directly
instead of capturing the provider object, so releasing a handle after provider
destruction cannot dereference a dangling provider pointer. Broker destruction closes
retained root descriptors and stops new opens without waiting indefinitely for leaked
caller handles. Caller-owned duplicated descriptors remain the caller's responsibility.

This does not make provider destruction a substitute for mount quiescence. A mount
adapter must still successfully quiesce and unregister, and must not unmount a
filesystem while caller operations remain active. The host regression test verifies
that an outstanding handle can outlive the broker object without a hang or
use-after-free; device mount ordering still requires adapter-level validation.


## Safe POSIX file-operation primitives (audited)

SafeCopyFileAt publishes staged copies with an atomic no-replace hard-link step. Explicit overwrite is currently rejected until a race-safe replacement contract is implemented. SafeMoveFileAt uses Linux renameat2 with RENAME_NOREPLACE, rejects overwrite requests, and checks the moved inode against the opened source. SafeDeleteFileAt first moves the opened regular file to a unique same-directory quarantine name with no-replace semantics, verifies inode identity, and only then unlinks it. Symlinks, directories and special files are refused. Move/delete fail closed on platforms without renameat2 with RENAME_NOREPLACE; callers must not advertise those operations as available until the platform capability is verified. The code and regression tests have been updated, but build/test execution remains pending.
