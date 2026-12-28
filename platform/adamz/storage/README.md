# Adamz Storage 0.1

The storage module defines opaque storage locations and entries, paginated listing, metadata lookup and provider-delegated copy/delete contracts.

## Provider registry baseline

`StorageProviderRegistry` provides thread-safe provider registration, metadata discovery, resolution by provider ID and unregister. It rejects duplicate/empty IDs, empty display names, providers with no advertised operations, and read-only providers that claim write/delete support.

The registry is non-owning: each provider object must outlive its registration. Callers must not retain a resolved provider pointer beyond the provider's lifetime or race provider destruction with calls.

## Safety boundary

The registry does not mount filesystems, access block devices, resolve raw paths, perform file I/O or authorize writes. Provider capability flags are descriptive, not proof of safety. Copy/delete remain provider contracts and must be gated by the platform's operation coordinator and authorization policy before a production provider implements them.

Opaque IDs must be generated and validated by concrete providers; they must never be interpreted as user-controlled filesystem paths. A future filesystem provider needs traversal/symlink defenses, mount-state checks, bounded I/O, atomic replacement rules, and explicit handling of special files.
