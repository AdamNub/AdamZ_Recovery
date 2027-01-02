# Security Policy

## Reporting a Security Vulnerability

Please do **not** open public issues containing exploitable details, device keys, or user diagnostic archives.

1. Contact the repository maintainers privately via GitHub Security Advisories (**Security → Advisories → Report a vulnerability**) on `AdamNub/AdamZ_Recovery`.
2. Include the affected commit SHA, module/file path, reproduction steps (preferably in an isolated host fixture), impact assessment, and any suggested remediation.
3. Maintainers aim to acknowledge reports promptly, validate the issue in isolation, and coordinate a fix before public disclosure.

## Security Boundaries & Deferred Features

Adamz Recovery enforces fail-closed security gates. The following capabilities remain **deliberately deferred/disabled** until independent verification and on-device qualification are complete:

- File restore (`PosixFileRestoreService` gated behind `IFileRestoreEnablementPolicy`)
- Partition restore (`TransactionalPartitionRestoreService` gated behind hardware/catalog/approval checks)
- Encrypted backups (suite, KDF, key-wrapping, and recovery-key review pending)
- Production ROM diagnostics enablement on target devices

## Automated Security Auditing

See `docs/security-audit-framework.md` (PR #6, branch `security-audit-framework`) for the standalone host filesystem, transaction/crash-recovery, authorization, archive/restore-gate, fault-injection, and static security audit framework. Automated host audits are **not** a production security certification.

## Scope Notes

- Upstream TWRP, AOSP, Linux kernel, and third-party library vulnerabilities should also be reported to their respective upstream maintainers.
- Never submit real user data, signing keys, or private device dumps with vulnerability reports.
