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

The update envelope carries a 64-byte Ed25519 signature over that exact message. Keys are limited to 256; IDs are limited to 64 allowed ASCII characters.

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
