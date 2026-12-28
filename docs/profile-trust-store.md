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

- Production persistence backend.
- Hardware-backed monotonic counter integration.
- Root-key rotation / root transition protocol.
- Offline root key ceremony, recovery and emergency revocation distribution.
- Official Ed25519 known-answer vectors using BoringSSL.
- Android build and test execution.

The current host test uses fake cryptography and in-memory persistence. It verifies state-machine and policy behavior only, not cryptographic correctness or durable rollback resistance.


## POSIX persistence adapter status

`PosixProfileTrustStorePersistence` uses a trusted directory file descriptor rather than an arbitrary path, no-follow opens, restrictive file-mode checks, a bounded binary encoding, SHA-256 corruption detection, advisory locking, compare-and-swap sequence checks, temporary-file writes, fsync, atomic rename and directory fsync. It is intended for recovery environments with POSIX file APIs.

The SHA-256 checksum is unkeyed. It detects accidental corruption but does not authenticate the state against an attacker who can rewrite the file. The adapter also cannot stop an attacker from restoring an older valid file. It currently stores the normalized state, not a root-signed snapshot envelope; therefore the trust-store verifier does not yet cryptographically reauthenticate persisted state on every boot.

Before production, add a signed persisted snapshot (including the complete revocation history), securely provision and verify the trust directory, and bind the accepted sequence to a hardware-backed monotonic counter or equivalent rollback-resistant primitive. The current test seeds a fixture file and tests load, commit, reload and stale compare-and-swap behavior with a fake digest provider only.
