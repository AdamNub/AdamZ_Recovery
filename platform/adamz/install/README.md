# Adamz Install

Install package metadata validation and pinned signature verification.

## Package signature verifier

`PinnedPackageSignatureVerifier` now implements the package-signature contract:

- Streams the package bytes in bounded chunks, with an 8 GiB maximum.
- Computes SHA-256 from the bytes actually read, rather than trusting the caller's digest.
- Requires the signature envelope to name the exact computed digest.
- Resolves the signer through an injected trust store and rejects revoked, mismatched or malformed Ed25519 keys.
- Verifies a domain-separated canonical message containing the key ID and package digest.
- Returns a bounded verification evidence reference for the install preflight result.

The implementation reuses the streaming SHA-256 provider and the existing Ed25519 verifier interface. Android recovery composition can use BoringSSL-backed providers. Host tests use fake digest and signature providers to exercise digest mismatch, revoked-key, invalid-signature and empty-package cases.

## Safety boundary

`InstallPreflightValidator` still performs metadata and signature preflight only. It does not write partitions, change slots, consume operation authorization or start installation. `writes_permitted` remains false.

## Production gaps

- A production package reader that opens the actual ZIP/package through a trusted storage provider is not wired.
- A persistent, updateable package-signing trust store is not wired.
- The parsed manifest supplied to preflight is not yet cryptographically bound to the manifest bytes extracted from the signed package. A trusted package parser and canonical manifest binding must be implemented before installation can be enabled.
- Payload extraction, target mapping, transactional partition writes, post-write verification and rollback/recovery handling remain unimplemented.
- The TWRP workflow UI is not yet connected to a production install backend.

Until these pieces are complete and tested on hardware, package installation and raw partition writes remain disabled.

## Installation history

`InstallHistoryService` tracks package installation metadata, outcomes, timestamps, signer key IDs, target slots, hardware IDs and bounded summaries:

- Assigns monotonic sequence numbers and enforces oldest-first bounded retention (default 256, max 512 entries).
- Validates package IDs, SHA-256 hex digests, slots, hardware IDs and printable ASCII summaries before recording.
- Supports conjunctive filtering (outcome, package ID, hardware ID, target slot, timestamp range, case-insensitive text search), ordering and result limits.
- Provides bounded, escaped JSON export (`ExportInstallHistoryJson`).
- Uses `PosixInstallHistoryStore` for crash-safe persistence: `O_NOFOLLOW`, single-link regular-file checks, mode `0600`, current-effective-user ownership, single-link regular-file validation, FNV-1a corruption checksum verification, `fsync`, and atomic rename. The FNV-1a value detects accidental corruption; it is not an authentication or tamper-proof signature. Failed saves leave in-memory state and sequence numbers unchanged.

This records metadata and results only; it never opens packages, writes partitions, or authorizes installation. Native TWRP UI wiring and recovery lifecycle integration remain pending.


Package header inspection is format recognition only. It does not authenticate a package, and its report deliberately leaves signature_verified=false. Installation must continue to rely on the separate package signature verifier and the install preflight's trusted evidence binding.
