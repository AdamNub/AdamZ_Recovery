# Adamz Recovery Implementation Status

Last updated: 2026-12-28

This tracker separates documentation, source implementation, tests, and device validation.

| Component | Specification | Source | Automated tests | Hardware validation |
|---|---|---|---|---|
| Master architecture | Complete | N/A | N/A | N/A |
| Repository map | Complete | Repository and branch catalog documented | N/A | N/A |
| Core types | Complete | Implemented 0.1 | Included; host CTest passed | N/A |
| Capability registry | Complete | Implemented 0.1 | Included; host CTest passed | N/A |
| Operation state machine | Complete | Implemented 0.1 | Included; host CTest passed | N/A |
| Operation Coordinator | Specified | Mandatory readiness gate now runs fresh verified discovery and compatibility assessment before bridge preflight and before approval consumption; device adapter currently permits only the explicit `inspect` operation with an assessed read-only capability; bridge identity must match fresh discovery | Host integration tests cover denial before approval consumption/submission, forged read-only destructive requests, and bridge/discovery identity mismatch; CI pending | Pending |
| Operation Monitor | Specified | Progress validation, terminal outcome mapping, completion verification and cancellation request contract implemented | Mock progress, success verification and cancellation lifecycle tests passed in CTest | Pending |
| Operation Journal | Specified | Thread-safe append-only in-memory event journal with per-operation reads and sequence validation | Dedicated CTest suite passed | Pending |
| Recovery Bridge | Specified | Interface contract added | Smoke compile test included; execution pending | Pending |
| Security policy engine and authorization registry | Specified | Deny-by-default policy and scoped in-memory approvals; structured sequenced audit events append to injected sink with bounded fields and failure propagation | Authorization and audit tests declared; CI pending | Pending; trusted UI, durable tamper-evident sink and hardware-backed protections not implemented |
| Storage and file service | Specified | Opaque storage contracts, thread-safe provider registry, validated read-only file listing/metadata facade, provider-reported mount state monitor, filesystem provider compatibility registry, and read-only mount/filesystem management facade implemented; concrete filesystem, I/O and mount providers pending | Storage registry, file-engine, mount-monitor and filesystem-provider tests passed in CTest | Pending |
| Backup and Vault | Specified | Backup manifest and service contracts plus metadata-only create/restore preflight validator implemented; encrypted Vault format pending independent review | Host tests cover verified identity, partition selection, duplicate/unknown targets, manifest digest shape, integrity gate, device/size mismatch and encryption denial; CI pending | Pending |\n| Install engine | Specified | Metadata-only package preflight validates verified device identity, package hardware compatibility, verifier-issued signature evidence, payload digest shape, unique targets, partition capacity and inactive-slot selection; no writer is enabled | Dedicated host/Soong test target added; CI pending | Pending |
| Universal UI | Designed | Pending | Pending | N/A |
| Network/cloud services | Specified | Optional network provider contract, in-memory session orchestrator, and bounded cloud transfer queue with provider-delegated chunk execution, opaque references, progress, pause/resume/retry/cancel and final digest comparison implemented; concrete transports/cloud adapters and durable queue pending | Dedicated host/Soong tests cover provider/session lifecycle and transfer state, bounded chunks, failures, retry, cancellation and digest mismatch; CI pending | Pending |
| Remote/PC Bridge | Specified | Remote session manager implements injected challenge authentication, mandatory local pairing/scope consent, short-lived read-only default sessions, operation allowlists, expiry/revocation and per-command local consent for destructive requests; transport, durable identity and audit pending | Dedicated host/Soong tests cover pairing, scope approval, expiry, revocation, unknown operations and destructive-command consent; CI pending | Pending |
| Plugin runtime/SDK | Specified | Manifest validation, strict version/API compatibility, capability allowlist, injected signature-verifier evidence, explicit permission consent, and start/stop/revoke lifecycle delegated to an injected sandbox host | Dedicated host and Soong test targets added; CI pending | Pending; sandbox host, package parser, signed format and isolation not production implementations |
| Update Center | Specified | Candidate preflight validates verified identity, exact hardware family, strict forward version progression and verifier-issued signature evidence; manual approval remains mandatory and installation is disabled | Dedicated host/Soong test target added; CI pending | Pending |
| Developer Studio | Designed | Workspace-bound typed task validator and injected PC/build-server submission contract; no shell execution or recovery-side Android compilation | Dedicated host and Soong test targets added; CI pending | Pending; UI, editor, authenticated agent and actual build backend not implemented |
| Universal device framework | Specified | Device profile schema, evidence-backed partition catalog, provider-backed partition discovery service, conservative Linux sysfs inventory normalization provider, bounded read-only POSIX `/sys/block` scanner and device-tree model/compatible evidence reader with fixture test sources, catalog-bound mapping verifier, scoped-approval safety guard, non-A/B, classic A/B, Virtual A/B and explicit three-/four-slot topology verifier with catalog peers required for every declared suffix; read-only packed AOSP bootloader_control v1 parser (one-to-four slot decoding) with CRC32 and reserved-field validation plus catalog-generation-bound slot-count/active-slot reconciliation, normalized logical-metadata validator, bounded liblp v10.0–10.2 decoder with primary/backup metadata-copy consistency enforcement, and BoringSSL SHA-256 provider and Ed25519 signature verifier source plus recovery Soong declarations added; cross-source device-tree/Android-property identity matching implemented. Signed bundle envelope verification checks trusted key IDs, revocation, Ed25519 signature, and strict payload/signature bounds. Strict AZPF v1 payload decoding and a signed-payload-only identity verifier are now source-implemented with malformed/truncated/trailing/duplicate rejection. Signed profile trust-store policy now supports root-signed monotonic updates, explicit permanent revocation, key-removal controls, and an atomic persistence interface; a POSIX crash-safe file backend with corruption checksum and atomic compare-and-swap is source-implemented; authenticated snapshot loading and POSIX file-level hardening are now source-implemented; a mandatory monotonic sequence-anchor interface and fail-closed reconciliation policy are source-implemented; generic Android recovery anchor adapter and signed provider-qualification gate contracts plus fake-service/fake-signature tests are source-implemented; secure counter provisioning lifecycle now checks signed provider qualification, rejects locked/corrupt/unsupported or mismatched state, provisions only from a zero/uninitialized state through a provider-enforced one-time atomic API, and re-inspects after ambiguous responses for crash/interruption recovery; a production-qualified secure counter provider/binding, actual hardware one-time provisioning, protected directory provisioning and root-key rotation remain pending. An authenticated profile-bound read-only boot-control source now accepts only a VerifiedDeviceProfilePayload, selects exactly one AZPF v2 region matching the verified hardware ID and expected profile reference, rejects AZPF v1/missing/ambiguous matches, and validates exact 32-byte bounds plus a catalog-generation-matched opaque mapping before requesting the read; a POSIX read-only Linux block reader now resolves opaque references through a privileged resolver, opens only direct /dev/block children without following symlinks, verifies block-device major/minor and exact capacity, and performs bounded pread; the current-catalog resolver now binds each request to a fresh catalog snapshot, verified mapping evidence and a trusted node-source interface; concrete kernel/device-mapper providers and controlled Android validation remain pending. Live fstab/GPT correlation, official AOSP fixture comparison and metadata-write support also remain pending. Android build/test execution remains unverified. | Host CTest suite passed 32/32 tests, including parser/validator, fake-provider discovery, Linux sysfs/block mapping, device identity, signed-bundle and payload decoding, profile trust-store, secure-counter adapter, slot topology, boot-control metadata, POSIX persistence and logical-metadata decoder coverage. The Android-only BoringSSL SHA-256 known-answer Soong test is declared but was not run. Tests use fixtures/fake crypto where documented and do not establish hardware or cryptographic-provider conformance | Pending |
| Build and release system | Specified | Canonical Soong library and host CMake target declared; source/manifest validator and GitHub Actions host-validation workflow added | Host CMake build passed; 32/32 CTest tests passed in CI run [52308641232](https://github.com/AdamNub/AdamZ_Recovery/actions/runs/52308641232); Android Soong/device build remains pending | Pending |

## Current milestone

Gate 1: source foundations. Core implementation and initial cross-module contracts are merged into the default `main` branch. A smoke-test target includes the contracts and exercises capability lookup, operation lifecycle, policy approval requirements, scoped approval expiry/replay behavior, mock Recovery Bridge coordinator submission, progress validation, verified completion, cancellation lifecycle, and journal append/read/sequence validation, and storage provider registry validation. Host CMake compilation and all 32 host CTest tests now pass in CI. Android Soong integration, recovery-image packaging, real Android runtime adapters, cryptographic-provider qualification and hardware validation remain unverified; this is not a bootable recovery release.

The liblp decoder fuzz harness is an opt-in Clang/libFuzzer target. It uses a deterministic fake digest provider to explore structural parsing and bounds; it is not cryptographic conformance testing. No fuzz run or sanitizer result is claimed.

No device-specific porting is authorized by this tracker. A device port begins only after the universal platform release candidate gate passes.

| Signed profile payload AZPF v2 | Specified | Decoder supports v1 identity-only and v2 signed boot-control region descriptors; exact 32-byte region and decimal offset validated | Decoder tests passed in host CTest | Pending |


## Linux block-mapping probe 0.2 follow-up

The POSIX sysfs probe now handles common Linux partition-link layouts: it follows validated kernel-owned per-disk partition links, requires the opened target to expose the sysfs partition attribute, skips helper directories, and parses major/minor and sector counts using strict decimal-only conversion. The fixture source covers a device-mapper entry, a physical partition symlink and an unrelated helper directory. These changes are merged into `main` and fetched back for verification. Host compilation and the complete 32-test CTest suite passed in CI; Android hardware validation remains pending.


## Verified device discovery pipeline 0.1

A read-only orchestration service now refreshes the partition catalog, validates verified device identity, obtains and verifies generation-bound live partition mappings, validates slot topology against the same catalog snapshot, and rejects publication if the catalog changes during probing. Fake-source tests cover success, partition/mapping/topology failures and concurrent catalog replacement. CMake and Soong declarations are added; host compilation and tests passed in CI.


## Boot-control metadata integrated discovery 0.2

The unified discovery result now carries optional verified boot-control metadata. A/B-like topologies require a source and fail closed on missing/invalid metadata; non-A/B topologies omit the field. The source contract now receives the current catalog and verified mappings at read time, avoiding stale generation-bound snapshots in long-lived source objects. The authenticated profile-backed source was refactored to use this current context. Test declarations remain in place; host compilation and tests passed in CI.


## Device Compatibility Assessment 0.1

Implemented a pure DeviceCompatibilityAssessor over VerifiedDeviceDiscovery. It validates snapshot generation consistency, verified identity, partition catalog uniqueness and sizes, full one-to-one mapping coverage and boot-control consistency. Output is capability-by-capability readiness with evidence references and blockers. Read-only discovery facts can be marked ready; incomplete mapping is unknown; missing A/B boot-control is blocked. Dynamic partition inspection remains unknown because discovery does not yet attach a fully validated liblp result. Mount, write, flash and format are explicitly blocked; destructive_operations_permitted is always false. Host CMake compilation and compatibility-assessment tests passed in CI; Android Soong compilation remains unverified.


## Operation preflight integration 0.1

The operation coordinator now requires a non-optional readiness gate. The device-framework adapter performs a fresh verified discovery and compatibility assessment for each submitted operation, requires the assessed hardware identity to match the Recovery Bridge identity, and allows only the explicit `inspect` operation with a capability marked ready for read-only use. The gate executes before bridge preflight and before any one-time approval is consumed. Missing, stale, unknown, blocked, mismatched, or non-read-only readiness fails closed. Host tests assert that a denied gate neither consumes a scoped approval nor reaches bridge submission. This integration remains source-level until CI, Android Soong compilation, and recovery-device validation complete.


## Read-only device inspection 0.1

Added a read-only inspection facade over fresh verified device discovery and compatibility assessment. The report contains verified identity, catalog generation, slot topology, and sanitized partition metadata; it deliberately omits block-device paths and opaque mapping references. Every inspection refreshes discovery, and the facade exposes no write, mount, flash, or format operation. Destructive capability remains explicitly false. A host test covers report content, read-only constraints, and generation refresh. Android Soong test declaration is included; CI and Android recovery compilation remain to be verified.


## Partition and slot management 0.1

Added a read-only partition/slot management facade. It refreshes verified discovery for every request, exposes a sanitized inventory with per-partition mapping verification, and resolves slotted partition bases only against the current verified topology and generation-matched opaque mapping. It rejects missing/unknown slots, applying slots to non-slotted partitions, unknown targets, and incomplete mappings. The result is a metadata reference only, not an authorization permit; writes, formatting, flashing, and boot-slot mutation remain unavailable. Host tests cover A/B inventory, active/inactive target resolution, invalid selections and fresh-generation behavior. Android Soong test declaration is included; CI and Android recovery compilation remain to be verified.


## Mount and filesystem management 0.1

Added a read-only filesystem management facade over the existing mount-state monitor and filesystem-provider registry. It returns sanitized mount/provider metadata without exposing opaque block-location identifiers, and admits only list, metadata-read and file-read validation against a provider-matched read-only mount snapshot. Write, delete and format operations are denied; no mount/umount syscall, filesystem probe or actual file I/O is implemented. The mount monitor remains a time-bounded provider-reported cache, not kernel truth, so production adapters must refresh and revalidate mount identity immediately before access. Host tests cover provider/type matching, supported read-only operations, rejection of read-write/unmounted states, and mutation denial. Android Soong declarations are included; CI and Android recovery compilation remain to be verified.


## Backup and restore preflight 0.1

Added a metadata-only backup/restore preflight validator. Backup planning requires a verified device identity, nonzero catalog generation, bounded opaque destination reference, unique known partition names and overflow-safe expected-size calculation. Restore planning requires a caller-reported successful integrity verification, manifest version/identity/timestamp/item validation, 64-character hexadecimal SHA-256 digest fields, unique selected items, matching target partition names and exact partition sizes. The initial path is restricted to the same verified hardware identity. Encrypted backups/restores are rejected until the Adamz Vault cryptographic format, KDF, key wrapping and recovery-key handling receive independent review. No partition reads/writes, archive creation, hashing, authorization consumption, or restore execution is implemented; the boolean integrity result is only an input contract and must later be backed by a trusted verifier. CMake and Soong host/device test declarations are integrated; CI remains pending.


## Install preflight 0.1

Added a metadata-only install preflight validator. It requires a verified device identity and catalog generation, checks package hardware compatibility, asks an injected signature-verifier trust boundary for evidence bound to the package digest, validates payload metadata and unique partition targets, enforces partition capacity, and directs slotted payloads only to a verified inactive slot. The result explicitly sets `writes_permitted=false`. Package byte parsing and hashing, pinned signer trust/revocation, actual partition writes, scoped authorization consumption, post-write verification, boot-slot activation and rollback are not implemented. The injected verifier is not yet a production-qualified implementation. Host CMake and Android Soong test targets are declared; CI and Android/device validation remain pending.


## Update Center preflight 0.1

Added metadata-only validation for an update candidate supplied by a future Update Center provider. The validator requires a verified device identity and nonzero catalog generation, exact hardware-family match, strict three-component numeric version advancement, and signature-verifier evidence bound to both candidate digest and declared signing key. It rejects downgrade/equal versions and malformed version strings. Its result always requires explicit user approval and always sets `installation_permitted=false`. Network discovery, authenticated repository metadata, downloading, package-byte hashing, pinned signer trust/revocation, durable anti-rollback anchoring, approval consumption, installation, post-install verification and rollback remain unimplemented. CMake and Soong test targets are declared; CI and Android/device validation are pending.


## Network service 0.1

Added an optional in-memory NetworkService over the existing provider contract. Providers register under validated IDs; capabilities are aggregated with provider namespaces; connection requests accept only bounded opaque profile references; sessions are tracked and bound to the registering provider. Invalid, disconnected or duplicate sessions are rejected, unknown sessions cannot be disconnected, and failed disconnects remain tracked rather than being silently discarded. Provider errors are propagated. The service does not store credentials or implement concrete transports, Wi-Fi/Ethernet setup, cloud storage, secret persistence, or transfer queues. Network is optional and the recovery core must remain usable offline. CMake and Soong test targets are declared; CI and Android/device validation remain pending.


## Cloud transfer engine 0.1

Added a provider-neutral upload/download transfer orchestrator. Jobs use bounded chunks and opaque account/session/local-object/remote-object references, track progress and attempts, and support pause, resume, retry and cancel. A job reaches completed state only when the provider reports the exact total byte count and a final SHA-256 digest matching the expected digest. Invalid references, unsupported directions, malformed digests, invalid chunk sizes, over-reported progress and integrity mismatch fail closed. No delete API is exposed.

The engine delegates each chunk to a provider adapter; it does not itself perform cloud or local file I/O, authenticate, calculate trusted digests, or persist transfer state. The current job queue is in-memory and does not survive restart. rclone and named cloud/network transports, browse/listing, encrypted Vault integration, durable resumability and authorization integration remain pending. Host CMake and Android Soong test declarations are added; CI/device validation remains pending.


## Remote management and PC Bridge session manager 0.1

Added a policy manager over the existing remote session contract. Pairing delegates challenge verification to an injected authenticator and requires local consent. A paired PC receives a ten-minute read-only default scope; requested scopes require local approval and are limited to one hour. Commands must be in the explicit operation allowlist. Standing destructive authority is rejected, and any command marked destructive requires a separate local approval at execution time. Sessions are bound to peer identity, expire and can be revoked.

This is not a remote transport or production PC Bridge. No listener, cryptographic handshake, TLS/Noise channel, replay-protected framing, persistent peer keys, device discovery, QR flow, file transfer, remote shell, durable audit log or command execution is implemented. The manager must be integrated with the operation coordinator and verified-device preflight by a separately reviewed command adapter. Network remains optional and local recovery remains offline-capable.


## Roadmap points 1–3 source foundation

Plugin Runtime/SDK 0.1, structured Security Audit 0.1, and Developer Studio task-submission foundation 0.1 are now source-integrated in CMake and Soong with dedicated test targets. The plugin runtime delegates authenticity verification, permission consent and sandbox enforcement to injected interfaces; no third-party code is loaded by this library. The audit logger delegates persistence and tamper protection to an injected sink. Developer Studio delegates all builds to a PC/build backend. CI and Android Soong validation are required before treating these modules as build-verified; production adapters and device/desktop integration remain pending.
