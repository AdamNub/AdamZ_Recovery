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
