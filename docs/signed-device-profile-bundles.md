# Signed Device Profile Bundles 0.1

Adamz Recovery accepts a device profile bundle only after validating its bounded envelope and Ed25519 signature against an explicitly provisioned trusted public-key set.

## Envelope

A bundle contains a bounded key identifier, canonical payload bytes (maximum 1 MiB), and a 64-byte Ed25519 signature.

The trusted key set is bounded to 256 entries. Every key must have a unique, syntactically valid ID and exactly 32 public-key bytes. Unknown and revoked keys are rejected. Malformed key sets fail closed.

## Cryptographic boundary

The generic verifier depends on `IEd25519SignatureVerifier`. Android recovery uses `BoringSslEd25519SignatureVerifier`, implemented with BoringSSL EVP Ed25519 verification. Host tests inject a fake verifier and therefore test envelope and policy behavior, not Ed25519 cryptography.

The verified result exposes the authenticated payload bytes and signer key ID. It does not parse the payload or make device identity verified by itself.

## Required follow-up before production

- Implement a strict canonical payload decoder with duplicate-field rejection, schema versioning, bounds, and deterministic encoding rules.
- Make the identity verifier consume only decoded profiles originating from `VerifiedDeviceProfilePayload`; do not accept caller-constructed unsigned profile rules in production.
- Provision root public keys through a reviewed release process; define rotation, revocation distribution, rollback protection, and recovery behavior when the trust store is unavailable.
- Add official Ed25519 known-answer vectors and tamper tests against the real BoringSSL implementation.
- Build and run Soong and host CMake tests in supported environments.

No production signing keys or real device profiles are included in this change.