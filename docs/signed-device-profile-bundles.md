# Signed Device Profile Bundles 0.2

Adamz Recovery accepts a device profile bundle only after validating its bounded envelope and Ed25519 signature against an explicitly provisioned trusted public-key set.

## Envelope and cryptographic boundary

A bundle contains a bounded key identifier, canonical payload bytes (maximum 1 MiB), and a 64-byte Ed25519 signature. The trusted key set is bounded to 256 entries. Every key has a unique syntactically valid ID and exactly 32 public-key bytes. Unknown and revoked keys are rejected.

The signature preimage is domain-separated and binds the exact key ID: ASCII `ADAMZ_DEVICE_PROFILE_V1`, a NUL byte, a two-byte big-endian key-ID length, the key-ID bytes, then the canonical payload bytes. Android recovery uses BoringSSL EVP Ed25519 verification. Host tests inject a fake verifier and do not validate Ed25519 cryptography.

## Canonical payload format

The payload is binary, not JSON. Bytes 0–3 are ASCII `AZPF`; bytes 4–5 are a big-endian version; bytes 6–7 are a big-endian profile count (1–4096). Each profile begins with eleven two-byte-length-prefixed printable-ASCII fields in this fixed order:

1. Device-tree compatible identifier
2. Expected device-tree model
3. Expected boot manufacturer
4. Expected boot product/model
5. Expected boot device codename
6. Expected boot hardware
7. Normalized manufacturer
8. Normalized product
9. Normalized codename
10. Normalized hardware ID
11. Unique profile reference

Every field is 1–256 bytes. Empty fields, control/non-ASCII bytes, truncation, duplicate compatible identifiers, duplicate profile references, invalid counts and trailing bytes are rejected.

### AZPF v1

Version 1 ends after the eleven identity fields. It remains supported for identity verification and carries no authenticated boot-control region. Calling `DecodeBootControlRegions` on v1 fails explicitly.

### AZPF v2

Version 2 appends four required fields to every profile, immediately after its eleven identity fields:

12. Source logical partition name
13. Byte offset as canonical unsigned decimal ASCII
14. Region length as canonical unsigned decimal ASCII; currently exactly 32
15. Evidence/reference label

These fields describe the exact AOSP `bootloader_control` v1 region for that profile. The decoder rejects non-decimal offsets/lengths, integer overflow, any region length other than 32, missing fields, and trailing bytes. The resulting `BootControlRegionProfile` is derived only from a `VerifiedDeviceProfilePayload`; its hardware ID and profile reference are copied from the same authenticated identity record. Since all four fields are mandatory in v2, devices without this AOSP layout must continue using v1 or a separately versioned reviewed schema rather than inventing an offset.

The signature authenticates the descriptor bytes, but does not prove that the location is correct or that the source reader is safe. Product profile authors must independently review each partition and offset against the target bootloader/AOSP implementation. At runtime, `ProfiledBootControlMetadataSource` still checks hardware identity, catalog generation, partition bounds and opaque verified mapping before asking a read-only reader for exactly 32 bytes. It never accepts a filesystem path or writes boot-control state.

## Required follow-up before production

- Profile signing and deterministic bundle-generation tooling.
- Official Ed25519 known-answer vectors and tamper tests against real BoringSSL.
- Independently reviewed boot-control offsets for every supported profile.
- A production read-only block-region reader with safe descriptor handling and exact bounded reads.
- Hardware-backed trust-store rollback protection, secure initial root-key provisioning and a reviewed root-key rotation protocol.
- Build and run host CMake and Android Soong tests in supported environments.
- AOSP fixture/differential testing and real-device validation.

No production signing keys or real device profiles are included.
