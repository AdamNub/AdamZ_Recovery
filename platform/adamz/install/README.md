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
