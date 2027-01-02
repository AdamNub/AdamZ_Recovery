# Adamz Recovery Security & Reliability Audit Framework

> **Disclaimer:** This framework provides automated defensive security checks, fault-injection tests, and structured reporting for host-testable components. It is **NOT** a production security certification and does **NOT** enable file restore, partition restore, encryption, or production ROM diagnostics.

## Overview

All framework code lives under `tools/security-audit/` so it never alters production build configuration, `Android.bp`, `CMakeLists.txt`, or deferred feature gates.

| Component | Path | Purpose |
|---|---|---|
| Fault-Injection Utilities | `tools/security-audit/include/adamz_audit/fault_injection.h` | Reusable C++17/POSIX injector for `ENOSPC`, `EIO`, `EINTR`, `EACCES`, short reads/writes, symlink swap races, directory replacement, cross-process `flock` contention, `fork()`+`SIGKILL` termination, and metadata corruption. |
| Report Collector | `tools/security-audit/include/adamz_audit/audit_report.h` | Structured finding collector and JSON serializer with fixture-detection helpers. |
| Filesystem Security Auditor | `tools/security-audit/src/fs_security_auditor.cpp` | Audits `SafeCopyFileAt`, `SafeMoveFileAt`, `SafeDeleteFileAt`, and `PosixRomDiagnosticSpool` for traversal, symlink/hard-link attacks, TOCTOU races, fd leaks, mount/dir replacement, unsafe deletion, permissions, temp-file preplants, and publication races. |
| Transaction & Crash-Recovery Auditor | `tools/security-audit/src/transaction_recovery_auditor.cpp` | Audits `OperationJournal`, `StartupGatedBackupArchiveStore`, `RomDiagnosticRecordCodec`, `PosixRomDiagnosticSpool`, and staged atomic publishing across `SIGKILL` phases, `ENOSPC`, `EIO`, `EINTR`, `EACCES`, short I/O, corrupted envelopes, replays, lock contention, and unmount invalidation. |
| Authorization Security Auditor | `tools/security-audit/src/authorization_security_auditor.cpp` | Audits `PolicyEngine`, `AuthorizationRegistry`, `AuthorizationFileRestoreApprovalGate`, and `AuthorizationBackupCreateApprovalGate` against expiry, replay, wrong target, changed parameters, mount-generation changes, duplicates, concurrent races (16 threads), UI bypass, and clock/verifier faults. |
| Archive & Deferred-Restore Auditor | `tools/security-audit/src/archive_restore_security_auditor.cpp` | Directly audits `PosixBackupArchiveStore`, `PosixFileBackupArchive`, and `PosixFileRestoreService` (traversal, offset gaps, bad digest commit, idempotent abort, replayed commit, stale `.adamz-tmp-*` preservation, post-commit byte tampering, live directory replacement fault, deferred restore fail-closed enablement gate, and zero-gen/missing-identity recovery rejection). |
| Diagnostics Retention Auditor | `tools/security-audit/src/diagnostics_retention_auditor.cpp` | Directly audits `PosixBootDiagnosticsStore` (bounded eviction, `0600`, corrupt trailing frame fail-closed, 4-thread concurrency), `PosixDiagnosticExportWriter` (confirmation, traversal, nested/oversized/symlink/overwrite rejection, `0600`), and `PosixDiagnosticsRetentionManager::EnforceGlobal` (consecutive scans + symlink fail-closed). |
| Storage & Mount Identity Auditor | `tools/security-audit/src/storage_mount_identity_auditor.cpp` | Directly audits `IsValidStorageMountIdentity`, `RegisteredStorageDirectoryProvider` (nonzero monotonic generations, verifier fail-closed at `Register`, `Quiesce`/`Unregister`), and `PosixReadOnlyStorageProvider` (symlink exclusion, forged/wrong-location/stale-generation token rejection, `Copy`/`Delete` denied). |
| Device Trust & Partition Mapping Auditor | `tools/security-audit/src/device_trust_mapping_auditor.cpp` | Directly audits `LogicalMetadataValidator`, `LogicalMetadataDecoder`, `PartitionSafetyGuard`, and `PosixProfileTrustStorePersistence` (empty-dir reset blocked, `0600` atomic updates, stale/unsigned commits rejected, 1-byte tamper detected). |
| Shared SHA-256 Helper | `tools/security-audit/include/adamz_audit/sha256.h` | Self-contained FIPS 180-4 SHA-256 digest provider reused by audit harnesses (zero external dependencies). |
| Static Security Analyzer | `tools/security-audit/static_security_audit.py` | Tokenizer-based C/C++ checker (not grep-only) covering all 9 static rule classes (`SA-FS-001`, `SA-FS-002`, `SA-EXEC-001`, `SA-SYS-001`, `SA-FD-001`, `SA-MEM-001`, `SA-INT-001`, `SA-PERM-001`, `SA-LOG-001`), with documented suppressions and `--self-test` fixtures. |
| Report Generator | `tools/security-audit/generate_security_report.py` | Combines all auditor outputs into `security-audit-report.json` and `security-audit-report.md` with all required fields, explicit unverified items, and limitations. |
| Orchestrator | `tools/security-audit/run_audit.py` | Compiles auditors against real `platform/adamz/` sources (`clang++` or `g++`), runs dynamic + static checks + negative self-tests, generates reports, and enforces fail-closed exit policy. |
| CI Workflow | `.github/workflows/security-audit-framework.yml` | Runs on relevant PRs, pushes to `security-audit-framework`, and manual dispatch; uploads reports & logs as artifacts and fails on confirmed critical findings or unverified required auditors. |

## Running Locally

```bash
# Run full audit (dynamic + static + negative fixtures + JSON/MD reports)
python3 tools/security-audit/run_audit.py --fail-on-critical --require-all-verified

# Run only static analyzer self-tests on isolated fixtures
python3 tools/security-audit/static_security_audit.py --self-test

# Run static analyzer on a specific path
python3 tools/security-audit/static_security_audit.py --target platform/adamz --out /tmp/static.json
```

On Android/Termux, set or rely on `$TMPDIR` (the framework honors `TMPDIR` automatically and never assumes `/tmp` is writable).

## False-Positive Handling & Inline Suppressions

Static rules are intentionally conservative. When a flagged call has been reviewed and proven safe, suppress it **with a mandatory justification**:

```cpp
// adamz-audit-allow: SA-SYS-001 reason=best-effort diagnostic fsync after validated write
(void)fsync(fd);
```

Suppressed entries are **never** silently discarded — they remain listed in `security-audit-report.json` with `verification_status: "suppressed_documented"` and their exact justification.

## Isolated Vulnerability Fixtures

- `tools/security-audit/fixtures/vulnerable/planted_vulns.cpp` intentionally violates all 9 static rules.
- `tools/security-audit/fixtures/safe/clean_examples.cpp` validates zero false positives on safe and documented-suppression patterns.
- Each C++ dynamic auditor also embeds an isolated negative fixture (`FS-FIXTURE-SYMLINK-001`, `FS-FIXTURE-PERM-001`, `TX-FIXTURE-INPLACE-001`, `AUTH-FIXTURE-BYPASS-001`) proving it detects real flaws rather than rubber-stamping.

## Report Schema

Every record in `security-audit-report.json` includes:
- `finding_id`
- `severity` (`critical` | `high` | `medium` | `low` | `info`)
- `affected_file`
- `location`
- `vulnerability_description`
- `reproduction_scenario`
- `recommended_remediation`
- `regression_test_reference`
- `verification_status` (`verified_pass` | `confirmed_finding` | `needs_review` | `suppressed_documented` | `unverified`)

## Limitations & Checks That Cannot Be Automated

1. **Physical power-loss durability:** Host `fork()`/`SIGKILL` tests validate userspace ordering and atomic rename logic, not flash translation layer (FTL), eMMC/UFS cache flushing, or sudden hardware power cuts.
2. **Android kernel & platform security:** SELinux enforcement, dm-verity, AVB verified boot, bootloader lock state, and kernel-specific `renameat2(RENAME_NOREPLACE)` behavior must be verified on real target hardware/kernels.
3. **Hardware-backed user presence:** Host authorization tests use a mock `ITrustedUserPresenceVerifier`; proving native TWRP touch/UI boundary authenticity requires on-device integration testing.
4. **Static analysis scope:** `static_security_audit.py` is a lightweight lexical/syntactic parser. It does not perform full C++ preprocessor/macro expansion, template instantiation, or inter-procedural taint analysis. Template/RAII fd wrappers outside the same block may require manual review (`needs_review`).
5. **No production certification:** Passing these automated checks does not certify Adamz Recovery for production deployment, nor does it authorize enabling deferred destructive capabilities.
