# Profile Trust Store 0.1

## Trust hierarchy

The profile trust store separates:
- an offline/pinned root Ed25519 public key, configured by a reviewed product release;
- profile-signing public keys authorized by a root-signed trust-store snapshot;
- signed device-profile bundles verified by one of those profile keys.

The root public key is supplied to `ProfileTrustStore` as a 32-byte value. This code does not provision or rotate that root.

## Signed update format

The signed update message is:

1. ASCII domain `ADAMZ_PROFILE_TRUST_STORE_V1`;
2. one NUL byte;
3. sequence number as unsigned 64-bit big-endian;
4. key count as unsigned 16-bit big-endian;
5. each key in supplied order: one-byte key-ID length, key-ID ASCII bytes, 32-byte Ed25519 public key, one-byte revoked flag (0 or 1).

The update envelope carries a 64-byte Ed25519 signature over that exact message. The complete revocation list is part of the signed preimage, not reconstructed only from the currently active key list. Keys are limited to 256; IDs are limited to 64 allowed ASCII characters.

## Update policy

- Sequence must be strictly greater than the currently persisted sequence.
- IDs and public keys must be unique.
- Existing keys cannot silently disappear: removal requires permanent revocation.
- Revocation is monotonic and cannot be undone by a later update.
- Unknown, malformed, duplicate, replayed, and invalidly signed updates fail closed.
- Persistence commits use compare-and-swap on the expected previous sequence to prevent concurrent lost updates.

## Persistence contract

`IProfileTrustStorePersistence` is responsible for loading and atomically committing the state. A production implementation must provide integrity protection, crash-safe atomic replacement, access control, and rollback resistance. A file-only store on ordinary writable storage cannot guarantee anti-rollback against an attacker who can restore an older image. Prefer a hardware-backed monotonic counter or a platform-protected rollback-resistant store, with an explicit fail-closed policy when unavailable.

The initial state must be provisioned by a trusted product release process. This module does not bootstrap an empty store from network data.

## Not implemented

- Production-qualified storage and hardware anchor backends.
- A production-qualified hardware/platform counter provider and product-specific Android recovery service binding. The generic Android recovery adapter contract is now source-implemented; it does not provide the counter.
- Root-key rotation / root transition protocol.
- Offline root key ceremony, recovery and emergency revocation distribution.
- Official Ed25519 known-answer vectors using BoringSSL.
- Android build and test execution.

The host policy tests use fake cryptography, in-memory persistence and a fake monotonic anchor. They exercise state transitions, rollback rejection and interrupted-commit reconciliation, but do not establish Ed25519 correctness, real hardware rollback resistance or production persistence security.


## POSIX persistence adapter status

`PosixProfileTrustStorePersistence` uses a trusted directory file descriptor rather than an arbitrary path, no-follow opens, restrictive file-mode checks, a bounded binary encoding, SHA-256 corruption detection, advisory locking, compare-and-swap sequence checks, temporary-file writes, fsync, atomic rename and directory fsync. It is intended for recovery environments with POSIX file APIs.

The serialized file now carries the 64-byte root signature alongside the complete key set and permanent-revocation history. `ProfileTrustStore::Load` reconstructs the canonical signed preimage and verifies that signature against the pinned root on every load. The SHA-256 checksum remains an unkeyed corruption check; it is not the authenticity mechanism. The POSIX adapter validates that the directory descriptor names a directory, rejects unsafe filenames, requires the state file to be owned by the effective user with mode 0600, uses no-follow opens, and bounds the file to 512 KiB.

`IMonotonicSequenceAnchor` is now mandatory in `ProfileTrustStore`. `Load` rejects a persisted sequence below the protected counter; when a valid root-signed snapshot is ahead because power failed after file commit, it verifies the signature first and then atomically advances the counter to reconcile the interrupted commit. `Apply` advances the counter after the durable compare-and-swap commit and fails closed if the anchor operation fails. This is a platform contract only: no hardware-specific backend is supplied yet. A production adapter must use a non-resettable, rollback-resistant primitive with atomic compare-and-advance; a normal file or ordinary writable partition is not acceptable. Secure directory provisioning, hardware backend integration and secure initial provisioning remain release blockers. The persistence fixture tests use a fake digest provider; trust-store policy tests use fake signature verification, so neither suite establishes cryptographic correctness.# Profile Trust Store 0.1

## Trust hierarchy

The profile trust store separates:
- an offline/pinned root Ed25519 public key, configured by a reviewed product release;
- profile-signing public keys authorized by a root-signed trust-store snapshot;
- signed device-profile bundles verified by one of those profile keys.

The root public key is supplied to `ProfileTrustStore` as a 32-byte value. This code does not provision or rotate that root.

## Signed update format

The signed update message is:

1. ASCII domain `ADAMZ_PROFILE_TRUST_STORE_V1`;
2. one NUL byte;
3. sequence number as unsigned 64-bit big-endian;
4. key count as unsigned 16-bit big-endian;
5. each key in supplied order: one-byte key-ID length, key-ID ASCII bytes, 32-byte Ed25519 public key, one-byte revoked flag (0 or 1).

The update envelope carries a 64-byte Ed25519 signature over that exact message. The complete revocation list is part of the signed preimage, not reconstructed only from the currently active key list. Keys are limited to 256; IDs are limited to 64 allowed ASCII characters.

## Update policy

- Sequence must be strictly greater than the currently persisted sequence.
- IDs and public keys must be unique.
- Existing keys cannot silently disappear: removal requires permanent revocation.
- Revocation is monotonic and cannot be undone by a later update.
- Unknown, malformed, duplicate, replayed, and invalidly signed updates fail closed.
- Persistence commits use compare-and-swap on the expected previous sequence to prevent concurrent lost updates.

## Persistence contract

`IProfileTrustStorePersistence` is responsible for loading and atomically committing the state. A production implementation must provide integrity protection, crash-safe atomic replacement, access control, and rollback resistance. A file-only store on ordinary writable storage cannot guarantee anti-rollback against an attacker who can restore an older image. Prefer a hardware-backed monotonic counter or a platform-protected rollback-resistant store, with an explicit fail-closed policy when unavailable.

The initial state must be provisioned by a trusted product release process. This module does not bootstrap an empty store from network data.

## Not implemented

- Production-qualified storage and hardware anchor backends.
- Hardware-specific monotonic counter backend and Android recovery adapter (the fail-closed anchor interface and reconciliation policy are implemented).
- Root-key rotation / root transition protocol.
- Offline root key ceremony, recovery and emergency revocation distribution.
- Official Ed25519 known-answer vectors using BoringSSL.
- Android build and test execution.

The host policy tests use fake cryptography, in-memory persistence and a fake monotonic anchor. They exercise state transitions, rollback rejection and interrupted-commit reconciliation, but do not establish Ed25519 correctness, real hardware rollback resistance or production persistence security.


## POSIX persistence adapter status

`PosixProfileTrustStorePersistence` uses a trusted directory file descriptor rather than an arbitrary path, no-follow opens, restrictive file-mode checks, a bounded binary encoding, SHA-256 corruption detection, advisory locking, compare-and-swap sequence checks, temporary-file writes, fsync, atomic rename and directory fsync. It is intended for recovery environments with POSIX file APIs.

The serialized file now carries the 64-byte root signature alongside the complete key set and permanent-revocation history. `ProfileTrustStore::Load` reconstructs the canonical signed preimage and verifies that signature against the pinned root on every load. The SHA-256 checksum remains an unkeyed corruption check; it is not the authenticity mechanism. The POSIX adapter validates that the directory descriptor names a directory, rejects unsafe filenames, requires the state file to be owned by the effective user with mode 0600, uses no-follow opens, and bounds the file to 512 KiB.

`IMonotonicSequenceAnchor` is now mandatory in `ProfileTrustStore`. `Load` rejects a persisted sequence below the protected counter; when a valid root-signed snapshot is ahead because power failed after file commit, it verifies the signature first and then atomically advances the counter to reconcile the interrupted commit. `Apply` advances the counter after the durable compare-and-swap commit and fails closed if the anchor operation fails. This is a platform contract only: no hardware-specific backend is supplied yet. A production adapter must use a non-resettable, rollback-resistant primitive with atomic compare-and-advance; a normal file or ordinary writable partition is not acceptable. Secure directory provisioning, hardware backend integration and secure initial provisioning remain release blockers. The persistence fixture tests use a fake digest provider; trust-store policy tests use fake signature verification, so neither suite establishes cryptographic correctness.

## Android recovery adapter contract 0.1

`AndroidRecoveryMonotonicAnchor` bridges `IMonotonicSequenceAnchor` to an injected `IAndroidSecureCounterService`. The service contract exposes a counter read and an atomic compare-and-advance operation. The adapter validates strictly increasing requests, preserves compare-and-swap conflicts, and propagates provider errors. It deliberately contains no fallback to a file, ordinary partition, property, timestamp, or software counter.

The adapter is not evidence that a device has a secure counter. A product must bind a reviewed implementation backed by a rollback-resistant primitive and document its reset/reflash/reboot guarantees, concurrency semantics, provisioning, access control and failure behavior. No universal Android API is assumed. When a qualified provider is absent or unavailable, trust-store operations must fail closed. Fake-service tests cover only the adapter contract and must not be cited as hardware validation.


## Signed Android counter-provider qualification 0.1

The qualification gate verifies a domain-separated Ed25519 statement binding the provider signing-key ID, exact provider ID, exact provider version, security-domain identifier and guarantee bitset. The configured policy pins a 32-byte public key and exact key/provider/version/domain identifiers. Required guarantees cover reboot persistence, recovery-reflash persistence, atomic compare-and-advance and access control. Unknown guarantee bits and incomplete/mismatched evidence are rejected.

This evidence is only as trustworthy as the qualification signing-key ceremony and the independent validation behind the signed claims. It is not live hardware attestation and does not prove that the connected service instance is the provider named in the statement. It does not automatically cover factory reset or other reset scenarios. A product must bind the verified provider to the actual secure service, protect and rotate/revoke qualification keys, and validate the counter on real hardware before enabling trust-store rollback protection. The included tests use a fake signature verifier; no cryptographic or hardware validation is claimed.
