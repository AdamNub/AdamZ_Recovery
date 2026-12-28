# Security Architecture

**Goal:** maximum practical protection while preserving a usable offline recovery environment.

## Security principles

1. Least privilege: each service receives only the capabilities it needs.
2. Explicit authorization: destructive and privileged operations require validated intent and policy checks.
3. Verify before use: packages, updates, plugins, and backup data must be checked before being trusted.
4. Fail closed: if device identity, partition mapping, signature, or integrity cannot be established, block the risky action.
5. Offline-first: security-critical local recovery must not require a cloud account.
6. Auditability: record security-relevant decisions and operation outcomes without exposing secrets.

## Protected areas

- **Flashing and partition operations:** validate target identity, partition existence, image compatibility, and operation preconditions.
- **Updates:** authenticate update metadata and verify package integrity/signature before installation. Failed updates must not silently be treated as successful.
- **Plugins:** validate package provenance, compatibility, declared permissions, and lifecycle. Isolate failures and revoke access when required.
- **Remote management:** require authenticated, explicitly enabled sessions. Remote access must not silently authorize destructive actions.
- **Backups (Adamz Vault):** planned encrypted backup support with authenticated encryption, protected key handling, integrity verification, and optional recovery-key workflows. Exact algorithms, formats, and key-derivation parameters require a separate reviewed specification before implementation.
- **Logs:** avoid recording passwords, private keys, tokens, or decrypted secret material.

## Security decision path

A privileged request passes through request validation, device/capability validation, policy authorization, and operation execution. A failed or ambiguous check blocks the operation and produces a useful diagnostic.

## Threat areas to address

Physical access to a booted recovery, malicious or malformed packages, compromised plugins, untrusted networks, stolen remote credentials, incorrect device profiles, rollback attempts, and corrupted backup media.

## Not yet implemented

This document is a design baseline, not a security certification. Secure boot interactions, verified boot state handling, cryptographic formats, plugin isolation, remote protocol details, key recovery, and signing-key operations require detailed designs, implementation, and testing.
