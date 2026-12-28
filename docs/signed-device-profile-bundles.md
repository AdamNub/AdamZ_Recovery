# Signed Device Profile Bundles 0.1

Adamz Recovery accepts a device profile bundle only after validating its bounded envelope and Ed25519 signature against an explicitly provisioned trusted public-key set.

## Envelope

A bundle contains a bounded key identifier, canonical payload bytes (maximum 1 MiB), and a 64-byte Ed25519 signature. The trusted key set is bounded to 256 entries. Every key must have a unique, syntactically valid ID and exactly 32 public-key bytes. Unknown and revoked keys are rejected. Malformed key sets fail closed.

## Cryptographic boundary

The generic verifier depends on `IEd25519SignatureVerifier`. Android recovery uses `BoringSslEd25519SignatureVerifier`, implemented with BoringSSL EVP Ed25519 verification. The signature preimage is domain-separated and binds the exact key ID: ASCII `ADAMZ_DEVICE_PROFILE_V1`, a NUL byte, a two-byte big-endian key-ID length, the key-ID bytes, then the canonical payload bytes. Duplicate trusted public keys are rejected even when their key IDs differ. Host tests inject a fake verifier and therefore test envelope and policy behavior, not Ed25519 cryptography.

The verified result exposes the authenticated payload bytes and signer key ID. It does not parse the payload or make device identity verified by itself.

## Canonical payload format: AZPF v1

The authenticated payload is a binary record, not JSON:

- Bytes 0–3: ASCII magic `AZPF`.
- Bytes 4–5: big-endian version, currently exactly `0x0001`.
- Bytes 6–7: big-endian profile count, 1–4096.
- Each profile contains exactly eleven fields in this order:
  1. device-tree compatible identifier
  2. expected device-tree model
  3. expected boot manufacturer
  4. expected boot product/model
  5. expected boot device codename
  6. expected boot hardware
  7. normalized manufacturer
  8. normalized product
  9. normalized codename
  10. normalized hardware ID
  11. unique profile reference

Each field is encoded as a two-byte big-endian length followed by 1–256 printable ASCII bytes. Empty fields, control/non-ASCII bytes, truncated records, unsupported versions, duplicate compatible identifiers, duplicate profile references, invalid counts, and trailing bytes are rejected. The decoder accepts only `VerifiedDeviceProfilePayload`, never raw unauthenticated bytes.

`SignedProfileBoundDeviceIdentityVerifier` wires this decoder to device-tree and Android boot-property reconciliation. It accepts an authenticated payload rather than a caller-supplied profile-rule vector. Production integration should use this verifier. The older `ProfileBoundDeviceIdentityVerifier` remains available for tests and transitional use and must not be used as the production trust boundary.

## Required follow-up before production

- A trust-store policy engine now verifies root-signed, domain-separated monotonic updates, retains permanent revocations, rejects silent key removal/resurrection and uses an atomic persistence interface. The initial root key must still be provisioned out-of-band through a reviewed release process.\n- Implement a production persistence backend with hardware-anchored rollback protection; the interface and in-memory tests do not themselves prevent storage rollback.\n- Design root-key rotation and emergency recovery as a separate authenticated root-transition protocol.
- Add official Ed25519 known-answer vectors and tamper tests against the real BoringSSL implementation.
- Add profile signing and deterministic bundle-generation tooling.
- Build and run Soong and host CMake tests in supported environments.
- Review profile-field normalization and schema evolution before publishing production profiles.

No production signing keys or real device profiles are included in this change.
