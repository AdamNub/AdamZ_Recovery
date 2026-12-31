# Android Data Encryption Architecture

Status: **Architecture proposal / not implemented as a production decryption feature**

## Goals

Adamz Recovery should support Android data decryption without making device-specific assumptions part of the universal core. The framework must detect the actual encryption model, request credentials only when needed, delegate cryptographic and hardware-backed operations to trusted Android/device implementations, and verify the resulting filesystem access before reporting success.

Initial compatibility targets:

1. Android File-Based Encryption (FBE), including device-encrypted (DE) and credential-encrypted (CE) storage.
2. Legacy Full-Disk Encryption (FDE), for devices whose Android version and vendor implementation still require it.
3. Metadata encryption and adoptable-storage encryption only as separately detected capabilities with explicit adapter support.

A capability being described here does not mean it is implemented, enabled, or validated.

## Universal architecture

The generic platform owns orchestration, capability reporting, credential-session lifetime, error normalization, audit events, and post-operation verification. Device-specific behavior is isolated behind a profile-selected adapter.

Suggested contracts (names are conceptual until implemented):

- `EncryptionManager`: coordinates detection, credential request, unlock, mount/access verification, and lock/session teardown.
- `IEncryptionCapabilityProvider`: reports supported encryption modes and exact supported operations with evidence and device-profile binding.
- `IDeviceEncryptionAdapter`: delegates to the platform/vendor recovery implementation; it must not implement replacement cryptography.
- `ICredentialInput`: supplies a transient user-entered PIN, password, or pattern through a protected UI channel.
- `ICredentialSession`: bounds credential lifetime and provides explicit clear/close semantics.
- `IDataAccessVerifier`: verifies expected filesystem and CE/DE access after the adapter reports success.
- `IEncryptionDiagnosticsSink`: emits sanitized state transitions and failure codes, never credentials, key material, or secret-derived values.

The core must not select an adapter from a model name alone. Selection requires a verified device profile and adapter qualification evidence. Unknown or conflicting evidence results in an unsupported/unknown state, not a best guess.

## FBE requirements

- Distinguish DE availability from CE availability. A mounted `/data` filesystem does not prove that CE user data is unlocked.
- Model user/profile unlock state explicitly; do not assume user 0 is the only user.
- Delegate fscrypt policy/key handling and Android vold integration to a qualified platform/device adapter.
- Use the legitimate KeyMint/Keymaster, Gatekeeper and other required hardware-backed services where the device implementation requires them.
- Never claim CE is decrypted until a verifier confirms access to credential-protected test paths or equivalent trusted evidence.
- Handle synthetic passwords, metadata encryption, wrapped keys, and vendor-specific key derivation only through the matching supported Android implementation.

## Legacy FDE requirements

- Detect FDE independently from FBE; do not infer it from Android release or partition names.
- Delegate credential verification and mapping setup to a qualified legacy Android implementation.
- Verify the resulting mapped block/filesystem state before exposing data.
- Do not downgrade, reformat, or rewrite encryption metadata as a fallback.

## Credential and secret handling

- Credentials are transient inputs, not settings or log data.
- Never persist credentials, derived keys, key blobs, or raw hardware responses in recovery logs, crash reports, backups, or analytics.
- Avoid copying secrets; clear mutable buffers on every success and failure path, and keep their lifetime limited to the adapter call/session.
- Do not expose credentials to plugins, remote management, cloud transfer, or PC Bridge APIs.
- Rate limiting and lockout behavior must remain under the legitimate Android security implementation; recovery must not provide brute-force attempts or bypasses.
- No custom cryptographic algorithms, key derivation, or substitute key storage. Use vetted Android/BoringSSL primitives only where a reviewed format explicitly requires them.

## Failure and safety behavior

- Wrong credentials must not trigger formatting, wiping, repair, or destructive fallback.
- Unsupported, locked, corrupt, or ambiguous encryption state fails closed with a sanitized diagnostic.
- Never mount encrypted data read-write until the platform's filesystem and encryption state are verified and the user explicitly authorizes the operation.
- A partially completed unlock must be torn down safely where possible; otherwise report recovery-required and preserve evidence without exposing secrets.
- Decryption support is an access operation; it must not be described as removing encryption or permanently decrypting the partition.

## Capability state model

Track each capability independently as:

- detected: evidence identifies the encryption mode;
- supported: a qualified adapter declares the exact operation;
- tested: automated tests pass for the adapter contract;
- integrated: recovery startup and credential UI supply the real adapter;
- enabled: runtime policy permits the operation for this verified device/session.

Unknown is not supported. No capability may skip a state or be marked enabled from interface presence alone.

## Validation gates before enablement

1. Verified device profile and encryption-mode evidence.
2. Qualified adapter for the exact Android/vendor implementation.
3. Credential UI/session lifetime and secret-redaction tests.
4. FBE CE/DE and multi-user tests, or FDE-specific tests as applicable.
5. Wrong-credential, interrupted-unlock, mount failure, corrupted metadata, and reboot tests.
6. Post-unlock filesystem and protected-data access verification.
7. Startup integration, sanitized persistent diagnostics, and explicit user consent.
8. Host CI, Android Soong/device build, and real-hardware validation.

## Current implementation status

This document is an architecture specification only. Adamz Recovery does not yet provide production FBE or FDE decryption. No encryption capability should be reported as enabled. The first device adapter must be added only after the universal contract and current backup/storage foundations are stable; device-specific behavior must remain isolated from the core.
