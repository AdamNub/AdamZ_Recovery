# Adamz Platform Source Modules

This directory contains device-independent contracts and host-testable foundations.

| Module | Path | Current scope |
|---|---|---|
| Customization | `customization/` | Validated theme profiles, contrast/motion checks and atomic POSIX profile persistence |
| UI Framework | `ui-framework/` | Capability-filtered navigation, dock/dashboard models and Core dispatch boundary |\n| Recovery Workflows | `workflows/` | Risk-classified, identity/catalog-bound workflow preflight and Core submission contract |
| Core | `core/` | Capability registry and operation lifecycle implementation |
| Recovery Bridge | `recovery-bridge/` | Privileged recovery boundary contract |
| Security | `security/` | Deny-by-default policy baseline |
| Storage | `storage/` | Opaque storage contract and provider registry baseline |
| Backup | `backup/` | Backup manifest and service contract |
| Update | `update/` | Verification and approved-install contract |
| Network | `network/` | Optional transport contract |
| Plugin Runtime | `plugin-runtime/` | Plugin manifest and broker contract |
| Remote | `remote/` | Scoped remote session contract |
| Device Framework | `device-framework/` | Device profile, partition/slot metadata verification, bounded Android liblp decoder and BoringSSL SHA-256 provider |
| Diagnostics | `diagnostics/` | Session-aware boot events, bounded POSIX persistent event store and read-only pstore/ramoops snapshot collector |

A contract is not a completed implementation. Modules that still lack concrete providers, persistence, cryptographic review, sandboxing, integration tests, or hardware evidence remain incomplete. No module in this tree should be assumed to perform actual device writes unless explicitly implemented and validated.
