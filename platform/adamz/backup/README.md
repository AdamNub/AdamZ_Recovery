# Adamz Backup

Backup contracts, preflight validation and a streaming backup engine for the universal recovery platform.

## Streaming backup engine 0.2

`StreamingBackupService` now implements bounded-memory backup creation and content verification over injected runtime adapters:

- Reads verified logical partitions in chunks no larger than 1 MiB.
- Requires a verified device identity and current partition-catalog generation before starting.
- Consumes a one-time approval bound by the adapter to the device, catalog generation, selected partition set and destination.
- Sends each chunk through an archive transaction and a SHA-256 digest session.
- Rechecks device identity and catalog generation before atomic archive commit.
- Aborts the archive transaction on read, digest, write, or stale-catalog failure.
- Verifies stored content by streaming it back and comparing SHA-256 digests.
- Rejects malformed manifests, duplicate partition entries, wrong-device archives, and partition-size mismatches.
- Keeps restore fail-closed until an atomic, generation-checked partition writer exists.

The runtime interfaces are deliberately injected: `IBackupPartitionSource`, `IBackupArchiveStore`, `IBackupDigestProvider`, `IBackupApprovalGate`, and `IBackupClock`. Their contracts require the device adapter to revalidate the exact block mapping for every read, the archive adapter to publish data and manifest atomically, the digest provider to supply a real SHA-256 implementation, and the approval adapter to consume trusted one-time evidence. Host tests use fake adapters and a deterministic test digest; that test digest is not cryptographic and is never a production provider.

## Explicit limitations

- No production nashc partition-source adapter is wired to this engine yet.
- No production archive-store implementation or crash-safe archive format is wired yet.
- No production approval-gate composition is wired yet.
- Encrypted backup remains disabled pending a reviewed Vault format, KDF, key wrapping and recovery-key design.
- Restore, partition writes and erase operations remain disabled pending a transactional, generation-checked writer and hardware validation.
- A passing host test does not prove recovery Soong compilation or device operation.

## Preflight

`BackupPreflightValidator` requires a verified identity and nonzero catalog generation, validates bounded opaque destinations and unique known partition selections, and calculates expected bytes with overflow checks. Restore preflight requires matching device identity, exact target sizes and a successful integrity-verification precondition. Cross-device restore is not admitted.

Host tests are registered with CMake/CTest and Android recovery Soong. Build declarations are not evidence of a successful build until CI reports a passing result.
