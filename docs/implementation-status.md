# Adamz Recovery Implementation Status

Last updated: 2026-12-28

This tracker separates documentation, source implementation, tests, and device validation.

| Component | Specification | Source | Automated tests | Hardware validation |
|---|---|---|---|---|
| Master architecture | Complete | N/A | N/A | N/A |
| Repository map | Complete | Repository and branch catalog documented | N/A | N/A |
| Core types | Complete | Implemented 0.1 | Included; execution pending | N/A |
| Capability registry | Complete | Implemented 0.1 | Included; execution pending | N/A |
| Operation state machine | Complete | Implemented 0.1 | Included; execution pending | N/A |
| Operation Coordinator | Specified | Initial policy-gated orchestration implemented; mock bridge integration added | Host integration test added; execution pending | Pending |
| Operation Monitor | Specified | Progress validation, terminal outcome mapping, completion verification and cancellation request contract implemented | Mock progress, success verification and cancellation lifecycle tests added; execution pending | Pending |
| Operation Journal | Specified | Thread-safe append-only in-memory event journal with per-operation reads and sequence validation | Dedicated CTest suite added; execution pending | Pending |
| Recovery Bridge | Specified | Interface contract added | Smoke compile test included; execution pending | Pending |
| Security policy engine and authorization registry | Specified | Deny-by-default policy plus scoped, expiring, single-use approval registry implemented (in-memory baseline) | Scope mismatch, missing trusted-presence assertion, replay and expiry tests added; execution pending | Pending |
| Storage and file service | Specified | Opaque storage contracts, thread-safe provider registry, validated read-only file listing/metadata facade, provider-reported mount state monitor and filesystem provider compatibility registry implemented; concrete filesystem, I/O and mount providers pending | Storage registry, file-engine, mount-monitor and filesystem-provider tests added; execution pending | Pending |
| Backup and Vault | Specified | Backup service/manifest contract added; Vault crypto pending review | Compile smoke coverage included; execution pending | Pending |
| Universal UI | Designed | Pending | Pending | N/A |
| Network/cloud services | Specified | Optional network provider contract added; cloud adapters pending | Compile smoke coverage included; execution pending | Pending |
| Remote/PC Bridge | Specified | Scoped session contract added; transport/auth pending | Compile smoke coverage included; execution pending | Pending |
| Plugin runtime/SDK | Specified | Manifest/broker contracts and SDK safety notes added; runtime pending | Compile smoke coverage included; execution pending | Pending |
| Update Center | Specified | Pending | Pending | Pending |
| Developer Studio | Designed | Pending | Pending | Pending |
| Universal device framework | Specified | Device profile schema, evidence-backed partition catalog, provider-backed partition discovery service, conservative Linux sysfs inventory normalization provider, bounded read-only POSIX `/sys/block` scanner and device-tree model/compatible evidence reader with fixture test sources, catalog-bound mapping verifier, scoped-approval safety guard, non-A/B, classic A/B, Virtual A/B and explicit three-/four-slot topology verifier with catalog peers required for every declared suffix; read-only packed AOSP bootloader_control v1 parser (one-to-four slot decoding) with CRC32 and reserved-field validation plus catalog-generation-bound slot-count/active-slot reconciliation, normalized logical-metadata validator, bounded liblp v10.0–10.2 decoder with primary/backup metadata-copy consistency enforcement, and BoringSSL SHA-256 provider and Ed25519 signature verifier source plus recovery Soong declarations added; cross-source device-tree/Android-property identity matching implemented. Signed bundle envelope verification checks trusted key IDs, revocation, Ed25519 signature, and strict payload/signature bounds. Strict AZPF v1 payload decoding and a signed-payload-only identity verifier are now source-implemented with malformed/truncated/trailing/duplicate rejection. Signed profile trust-store policy now supports root-signed monotonic updates, explicit permanent revocation, key-removal controls, and an atomic persistence interface; a POSIX crash-safe file backend with corruption checksum and atomic compare-and-swap is source-implemented; authenticated snapshot loading and POSIX file-level hardening are now source-implemented; a mandatory monotonic sequence-anchor interface and fail-closed reconciliation policy are source-implemented; generic Android recovery anchor adapter and signed provider-qualification gate contracts plus fake-service/fake-signature tests are source-implemented; secure counter provisioning lifecycle now checks signed provider qualification, rejects locked/corrupt/unsupported or mismatched state, provisions only from a zero/uninitialized state through a provider-enforced one-time atomic API, and re-inspects after ambiguous responses for crash/interruption recovery; a production-qualified secure counter provider/binding, actual hardware one-time provisioning, protected directory provisioning and root-key rotation remain pending. An authenticated profile-bound read-only boot-control source now accepts only a VerifiedDeviceProfilePayload, selects exactly one AZPF v2 region matching the verified hardware ID and expected profile reference, rejects AZPF v1/missing/ambiguous matches, and validates exact 32-byte bounds plus a catalog-generation-matched opaque mapping before requesting the read; a POSIX read-only Linux block reader now resolves opaque references through a privileged resolver, opens only direct /dev/block children without following symlinks, verifies block-device major/minor and exact capacity, and performs bounded pread; the current-catalog resolver now binds each request to a fresh catalog snapshot, verified mapping evidence and a trusted node-source interface; concrete kernel/device-mapper providers and controlled Android validation remain pending. Live fstab/GPT correlation, official AOSP fixture comparison and metadata-write support also remain pending. Android build/test execution remains unverified. | Host parser/validator tests include divergent-valid-copy rejection; fake-provider discovery success/failure/identity-continuity tests and Linux adapter, POSIX sysfs and device-tree, cross-source identity verifier and Android boot-property adapter fixture test sources added; Android SHA known-answer test source, signed-bundle envelope tests and signed-payload decoder and profile trust-store tests now cover signed-snapshot tampering, revocation-history consistency, monotonic rollback rejection and interrupted-commit reconciliation; Android anchor adapter fake-service tests cover forwarding, compare-and-swap conflicts, invalid advances and provider errors; counter provisioning tests cover first provisioning, idempotency, lost-response recovery, corrupt state, provider mismatch and invalid signatures; slot-topology tests cover two-, three- and four-slot layouts, suffix ordering/duplicates/gaps and missing catalog peers; boot-control metadata tests cover AOSP `_a` suffix parsing, CRC known-answer, malformed size/magic/reserved bits, bootability, three-/four-slot matching, stale evidence and active-slot mismatch; profiled boot-control source tests cover exact bounded reads, mapping generation, identity mismatch, bounds and reader failures; POSIX persistence tests cover file load/commit/reload/stale writes; all execution pending | Pending |
| Build and release system | Specified | Pending | Pending | Pending |

## Current milestone

Gate 1: source foundations. Core implementation and initial cross-module contracts have been added on branch `platform/foundation-v0.1`. A smoke-test target includes the contracts and exercises capability lookup, operation lifecycle, policy approval requirements, scoped approval expiry/replay behavior, mock Recovery Bridge coordinator submission, progress validation, verified completion, cancellation lifecycle, and journal append/read/sequence validation, and storage provider registry validation. The source must be fetched, compiled, and tested in a real C++17 environment before it can be marked verified.

The liblp decoder fuzz harness is an opt-in Clang/libFuzzer target. It uses a deterministic fake digest provider to explore structural parsing and bounds; it is not cryptographic conformance testing. No fuzz run or sanitizer result is claimed.

No device-specific porting is authorized by this tracker. A device port begins only after the universal platform release candidate gate passes.

| Signed profile payload AZPF v2 | Specified | Decoder supports v1 identity-only and v2 signed boot-control region descriptors; exact 32-byte region and decimal offset validated | Decoder tests added; execution pending | Pending |


## Linux block-mapping probe 0.2 follow-up

The POSIX sysfs probe now handles common Linux partition-link layouts: it follows validated kernel-owned per-disk partition links, requires the opened target to expose the sysfs partition attribute, skips helper directories, and parses major/minor and sector counts using strict decimal-only conversion. The fixture source covers a device-mapper entry, a physical partition symlink and an unrelated helper directory. These changes are committed on platform/foundation-v0.1 and fetched back for verification. Compilation, automated test execution and Android hardware validation remain pending.


## Verified device discovery pipeline 0.1

A read-only orchestration service now refreshes the partition catalog, validates verified device identity, obtains and verifies generation-bound live partition mappings, validates slot topology against the same catalog snapshot, and rejects publication if the catalog changes during probing. Fake-source tests cover success, partition/mapping/topology failures and concurrent catalog replacement. CMake and Soong declarations are added; compile and test execution remain pending.


## Boot-control metadata integrated discovery 0.2

The unified discovery result now carries optional verified boot-control metadata. A/B-like topologies require a source and fail closed on missing/invalid metadata; non-A/B topologies omit the field. The source contract now receives the current catalog and verified mappings at read time, avoiding stale generation-bound snapshots in long-lived source objects. The authenticated profile-backed source was refactored to use this current context. Test declarations remain in place; compilation and test execution are pending.


## Device Compatibility Assessment 0.1

Implemented a pure DeviceCompatibilityAssessor over VerifiedDeviceDiscovery. It validates snapshot generation consistency, verified identity, partition catalog uniqueness and sizes, full one-to-one mapping coverage and boot-control consistency. Output is capability-by-capability readiness with evidence references and blockers. Read-only discovery facts can be marked ready; incomplete mapping is unknown; missing A/B boot-control is blocked. Dynamic partition inspection remains unknown because discovery does not yet attach a fully validated liblp result. Mount, write, flash and format are explicitly blocked; destructive_operations_permitted is always false. Host and Soong test targets are declared, but no compilation or test execution has been performed.
