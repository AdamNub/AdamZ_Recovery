# Tracks 4–8 Audit & Completion Ledger

This document tracks the five universal-platform engineering tracks assigned separately from Tracks 1–3 (Core security & auth, TWRP native action blocking, Backup/restore crash consistency).

> **Disclaimer:** Automated host audits and build-script checks are **NOT** a production security certification and **NOT** proof of physical device compatibility. Deferred features remain disabled/fail-closed.

## Scope & Ownership

- **Base commit audited:** `upstream/main` @ `74ef64ca`
- **Build declarations verified:** `138` unique Soong modules across `3` `Android.bp` files (`3` static libraries, `1` daemon binary `adamz-rom-diagnostics`, `134` `cc_test` modules). Zero unreferenced `*/src/*.cpp` or `*/tests/*.cpp` files.
- **Static analyzer baseline (`static_security_audit.py`):** `298` files scanned — `confirmed=0`, `critical=0`, `suppressed_documented=20`, `needs_review=21` (`fd_ownership_check: 8`, `integer_overflow_check: 13`).

## Track-by-Track Status

| Track | Area | Auditor / Evidence | Host Audit Status | Remaining Non-Host / Upstream Work |
|---|---|---|---|---|
| **4** | Diagnostics integrity, concurrency & global retention | `tools/security-audit/src/diagnostics_retention_auditor.cpp` | Audits `PosixBootDiagnosticsStore` (bounded eviction, `0600`, corrupt trailing frame fail-closed, 4-thread concurrency), `PosixDiagnosticExportWriter` (confirmation, traversal, nested, oversized, symlink, overwrite, `0600`), and `PosixDiagnosticsRetentionManager::EnforceGlobal` (consecutive independent scans + symlink fail-closed). | Single canonical `/data/misc/adamz-diagnostics` UID/GID/SELinux contract across Android & recovery, real physical power-loss durability, and SELinux-enforcing device tests. |
| **5** | Storage & mount identity | `tools/security-audit/src/storage_mount_identity_auditor.cpp` | Audits `IsValidStorageMountIdentity` (all-or-nothing), `RegisteredStorageDirectoryProvider` (nonzero monotonic generations, verifier fail-closed on deny/error/throw at `Register`, `Quiesce` blocks opens, `Unregister` + equal-gen replay rejected), and `PosixReadOnlyStorageProvider` (symlink exclusion, forged/wrong-location/stale-generation token rejection, `Copy`/`Delete` denied even with auth). | Real kernel mount/unmount propagation adapters and on-device filesystem/encryption qualification. |
| **6** | Device trust, cryptography & partition mapping | `tools/security-audit/src/device_trust_mapping_auditor.cpp` | Audits `LogicalMetadataValidator` (stale gen, wrong hw, bad slot, overlap, OOB, uncatalogued, `uint64_t` overflow), `LogicalMetadataDecoder` (empty/zero/bad-magic), `PartitionSafetyGuard` (no approval, unverified/wrong hw, stale map, read-only, oversized), and `PosixProfileTrustStorePersistence` (empty-dir reset blocked, `0600` atomic advance, stale/unsigned rejected, 1-byte tamper detected). | On-device BoringSSL/Ed25519 qualification, hardware monotonic counter anchoring, and live fstab/GPT/dm-verity correlation. |
| **7** | Cross-module integration & build declarations | `scripts/validate-adamz-tree.py`, `scripts/list-soong-modules.py`, `scripts/test-build-scripts.sh`, `tools/security-audit/run_audit.py` | `138` unique Soong modules, CMake/Soong parity OK, zero unreferenced `.cpp` sources/tests; `run_audit.py` now runs **7 dynamic C++17 auditors** + static analyzer. | Only intentional asymmetry: `logical_metadata_decoder_fuzzer.cpp` (CMake-only fuzzer) and 3 Android-only BoringSSL tests (Soong-only). Full Android Soong smoke remains blocked outside `platform/adamz/` by missing `dalvik/dx` dependencies (`droiddoc-templates-sdk`, `junit-host`). |
| **8** | Documentation & final source cleanup | `README.md`, `SECURITY.md`, `CHANGELOG.md`, `NOTICE`, `docs/release-qualification-checklist.md`, `scripts/generate-sbom.py` | `README.md` updated to lead with universal workspace initialization (`scripts/init-platform-source.sh`, `manifests/platform-source-lock.json`); `nashc` explicitly separated as reference-only device-port material; historical test counts marked as snapshots. | ~55 existing test files under `platform/adamz/` still pass literal `"/tmp/..."` to `mkdtemp()` (deliberately not mass-edited here to avoid colliding with Tracks 1–3). Final Apache-2.0 `LICENSE`/SPDX headers and branch-protection ruleset verification remain release-gate items. |

## Verification Rule

Follow the repository's sequential validation order before any final parallel run:
1. Host CI (`restore-validation.yml`)
2. Source Validation (`source-validation.yml`)
3. Security & Reliability Audit Framework (`security-audit-framework.yml` — all 7 dynamic auditors + static analyzer, `--fail-on-critical --require-all-verified`)
4. Android Soong Smoke (`android-soong-smoke.yml`)
5. Release/merge gate review
