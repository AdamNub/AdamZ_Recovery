# Adamz Device Framework

Universal device identity, compatibility and hardware abstraction contracts.

## Partition discovery catalog 0.1

`PartitionCatalog` accepts a provider-supplied partition snapshot only when the device identity is marked verified and complete, the snapshot has evidence, and each partition has bounded logical metadata and its own evidence reference. It rejects duplicate logical names, invalid identifiers, empty/oversized metadata, zero-sized partitions, contradictory writable/non-mountable flags, and replacement by a different hardware identity while a catalog is active.

The catalog provides a monotonically increasing in-process generation, snapshot listing, exact logical-name lookup and clearing. It deliberately stores no raw block-device paths and exposes no partition mutation API. The writable and mountable flags are discovery metadata, not authorization or proof of current device state. Every destructive operation must independently re-query identity and target mapping, perform preflight, and require scoped approval.

This is a host-side metadata catalog, not a hardware discovery backend. It does not scan sysfs, parse fstab, inspect GPT/MBR, resolve by-name symlinks, detect dynamic partition metadata, or verify physical block mappings. Those adapters and their device-specific evidence need separate implementation and validation.

## Provider-backed partition discovery 0.1

`IPartitionDiscoveryProvider` defines the adapter boundary for live device identity and partition evidence. `PartitionDiscoveryService` requests one provider snapshot, submits it to `PartitionCatalog` for structural validation and identity continuity checks, then returns the committed catalog snapshot. A failed probe or rejected snapshot leaves the prior catalog unchanged.

This layer does not implement a sysfs, device-tree, fstab, GPT/MBR, or by-name scanner. A provider must be independently reviewed and must not treat profile data or user input as verified hardware evidence. The service does not authenticate the provider, prove evidence freshness, expose raw block paths, or authorize writes; destructive operations still require fresh mapping verification and scoped approval.

## Partition mapping verifier 0.1

`PartitionMappingVerifier` checks provider-supplied mapping evidence against one exact partition-catalog snapshot. It requires a verified hardware identity, matching hardware ID, matching catalog generation, exact logical partition membership, exact size agreement, bounded opaque target references and evidence references. It rejects duplicate logical mappings and ambiguous cases where multiple logical partitions resolve to one target reference.

The output contains only opaque target references, logical names, sizes, generation and evidence references. Path-like strings and raw device paths are rejected by the reference syntax. A mapping is valid only relative to the snapshot generation used to verify it; callers must refresh and reverify after rediscovery or topology changes.

This is a consistency verifier, not a trusted hardware probe. It cannot prove that evidence is truthful, that an opaque target still points to the same kernel block device, or that the mapping is safe to write. No block-device open, ioctl, read, write, flash or erase operation exists here. Production integration must obtain evidence from a privileged, independently reviewed probe and revalidate immediately before each sensitive operation.

## Partition safety guard 0.1

`PartitionSafetyGuard` is a final metadata-and-approval gate for flash, wipe, format and restore requests. It requires a verified catalog identity to match a freshly queried identity, a mapping tied to the current catalog generation and exact logical target, matching partition capacity, a write-capable partition declaration, and (for format) a mountable partition declaration. It then consumes a one-time approval scoped to the exact caller, operation, logical target and parameter fingerprint before returning an opaque-target permit.

The guard does not execute operations, open block devices, or make a permit durable. Its returned permit is an in-process decision and must not be cached or reused after device topology changes. The caller must perform a fresh identity/mapping check immediately before dispatch and must pass the operation through the central coordinator. The current authorization registry is an in-memory baseline whose trusted-presence assertion is caller-supplied; it is not production-grade human authentication. This guard is therefore a host-testable safety layer, not a production security boundary on its own.

## Slot and dynamic partition topology verifier 0.2

`SlotTopologyVerifier` validates provider-supplied topology against one exact verified partition catalog. It distinguishes non-A/B, classic A/B, Virtual A/B and explicit multi-slot layouts. Existing A/B evidence with no explicit suffix list remains compatible and resolves to `a,b`; multi-slot devices must explicitly declare contiguous suffixes `a,b,c` or `a,b,c,d`. The active slot must belong to that declaration, and every declared slotted base must have a matching catalog entry for every suffix.

Virtual A/B remains a two-slot scheme and requires metadata-presence evidence. The separate multi-slot scheme is limited to three or four non-Virtual-A/B slots. Duplicate, gapped, unsupported or contradictory suffix declarations fail closed. Dynamic partition group names, member uniqueness, catalog membership and aggregate member sizes are also checked.

The result retains the exact catalog generation, declared suffix set and probe evidence reference. The boot-control metadata discovery layer compares its parsed slot count and active suffix against this verified topology. This verifier still consumes provider-supplied evidence; it does not independently prove that a provider's probe is trustworthy. It does not switch slots, mutate boot-control metadata, create/merge snapshots, or perform block I/O.
## Logical partition metadata validation 0.1

`LogicalMetadataValidator` validates a decoded model against one verified partition-catalog snapshot. It checks hardware identity and generation binding, bounded geometry and metadata-copy offsets, slot bounds, table counts, unique names, group references, catalog membership, contiguous logical extents, physical device bounds, logical-block alignment, exact catalog size agreement, metadata-reserved region separation, and group capacity.

The validator consumes decoded fields only. It does not discover devices, open block devices, switch slots, create or merge snapshots, or write metadata. Its result is a consistency check and not proof that the source metadata or hardware probe is authentic.

## liblp binary decoder 0.1

`LogicalMetadataDecoder` is a bounded binary reader for Android liblp major version 10, minor versions 0–2. It validates geometry/header/table SHA-256 checksums, descriptor bounds and coverage, version-specific attributes, block-device/group/partition tables, linear and zero extents, slot suffix flags, physical bounds and overlap, and the reserved metadata region. It parses both selected-slot metadata copies when present: if both validate, their normalized contents must agree; if only one validates, that copy is used. It also falls back to the backup metadata copy if the primary is invalid. It also falls back to the backup geometry copy when the primary geometry is invalid; two valid but conflicting geometry copies are rejected.

The parser currently applies a 16 MiB metadata-copy cap and bounded table-count limits. It does not yet support every possible liblp extension, probe physical block-device identity, or handle metadata writes. It requires an in-memory image supplied by a trusted caller.

## SHA-256 adapter status

`ISha256Provider` keeps checksum computation injectable. The Android-specific `BoringSslSha256Provider` uses BoringSSL EVP. `Android.bp` now declares a recovery-available static library (`libadamz_liblp_metadata`) and a recovery test target (`adamz_liblp_sha256_recovery_tests`) linked against `libcrypto`. The test source includes the standard SHA-256 `abc` known-answer vector and exercises decoder checksums using the real provider. These Soong modules have **not yet been built or run** in an Android recovery tree, so integration is source-declared but not build-verified. Host CMake tests continue to use an injected fake digest provider and do not validate cryptographic correctness.

## liblp fuzzing 0.1

A Clang/libFuzzer entry point is provided at `fuzz/logical_metadata_decoder_fuzzer.cpp`. It caps inputs at 32 MiB and invokes the decoder with a deterministic zero-digest test provider so zero-checksum synthetic inputs can exercise parser bounds and structural validation. This harness is for memory-safety and malformed-input exploration; it is not a cryptographic checksum test and must never be linked into a production recovery image.

Build from `platform/adamz/core` with a Clang toolchain:

```sh
cmake -S . -B build-fuzz -DADAMZ_BUILD_TESTS=OFF -DADAMZ_BUILD_FUZZERS=ON -DCMAKE_CXX_COMPILER=clang++
cmake --build build-fuzz --target adamz_liblp_decoder_fuzzer
./build-fuzz/adamz_liblp_decoder_fuzzer corpus -max_len=33554432
```

The harness and CMake target have been added but have not been compiled or run. Official AOSP-generated golden fixtures, differential comparison with liblp, a maintained fuzz corpus, sanitizer runs, and independent crypto review remain required before production use.

AOSP references:
- https://android.googlesource.com/platform/system/core/+/refs/heads/main/fs_mgr/liblp/include/liblp/metadata_format.h
- https://android.googlesource.com/platform/system/core/+/refs/heads/android14-release/fs_mgr/liblp/reader.cpp

## Linux partition discovery adapter boundary 0.1

`LinuxPartitionDiscoveryProvider` converts normalized Linux sysfs inventory records into the common partition catalog format. It consumes an injected inventory source and a separate verified-device-identity source. It excludes unnamed whole disks and entries without Android `PARTNAME`, rejects duplicate or malformed names, missing evidence, zero sizes and byte-conversion overflow, and converts sysfs 512-byte sector counts into bytes.

The adapter deliberately reports filesystem type as unknown and sets both mountable and writable to false. The sysfs read-only flag is retained as input evidence but is not treated as proof that a partition is safe to modify. Kernel device names and raw paths are not exported into the catalog. Device identity is never inferred from sysfs names and must be supplied by an independent identity source.

This increment adds the normalized provider boundary and fake-source tests only. A production POSIX sysfs reader, bootloader/device-tree identity verifier, fstab/GPT correlation, dynamic-partition reconciliation, freshness guarantees and privileged probe authentication are still pending. It does not open device nodes or perform block I/O.

## POSIX Linux sysfs reader 0.1

`PosixLinuxSysfsInventorySource` implements a read-only scanner rooted at `/sys/block` (the root is injectable for isolated fixtures). It enumerates top-level block-device entries and one level of real child directories, identifies partition directories through the sysfs `partition` attribute, and reads bounded `size`, `ro`, and `uevent` attributes. It extracts `PARTNAME`, uses strict unsigned-decimal parsing, caps attribute size and directory-entry count, and fails the snapshot on malformed attributes or incomplete enumeration. It avoids following child symlinks such as `holders` and `slaves`, and never opens a `/dev` node.

The scanner's kernel names and evidence references are diagnostic metadata only; no raw device path is exported. Its snapshot reference is an in-process diagnostic label, not a cryptographic attestation or freshness proof. The reader does not discover device identity, filesystem type, mount state, mapper relationships, GPT metadata, dynamic partitions or Virtual A/B. It is not sufficient by itself to populate a writable catalog or authorize operations. The Linux inventory must still be combined with an independently verified identity source and additional topology/mapping probes.

The fixture test source exercises nested partition discovery, PARTNAME extraction, sector counts, read-only flags, invalid flags and numeric overflow. These tests have been declared in CMake and Soong but have not been built or executed.

## Device-tree identity evidence reader 0.1

`PosixDeviceTreeIdentitySource` reads the flattened device-tree `model` and NUL-delimited `compatible` properties from an injectable root (default `/proc/device-tree`). It bounds property reads to 16 KiB, bounds compatible entries, rejects empty/malformed values and control characters, and uses read-only file descriptors. It returns raw evidence only; it does not derive a codename, manufacturer, product identity, hardware ID, or set `DeviceIdentity.verified`.

This evidence is not independently authenticated. A production identity verifier still needs to cross-check multiple trustworthy sources, define device-family/codename mapping rules, detect conflicting properties, and bind the result to a boot/session identity. The device-tree property reader is not a write authorization source and does not authorize partition operations.

Fixture tests cover valid NUL-delimited properties, malformed empty compatible entries and oversized properties. Build/test declarations are source-only and have not been executed.

## Cross-source device identity reconciliation 0.1

`ProfileBoundDeviceIdentityVerifier` combines two independently read evidence sets: device-tree `model` and `compatible` values, plus Android boot identity properties (manufacturer, product, device and hardware). It returns a verified `DeviceIdentity` only when all required values exactly match one complete reviewed profile rule. Missing evidence, no match, duplicate/ambiguous rules, or conflicting values fail closed.

The profile rule supplies the normalized manufacturer, product, codename and hardware ID. The verifier does not infer these values from strings or use fuzzy matching. Profile references must be unique. The verifier accepts its rule set from its caller; this code does not authenticate the rule database. Production must package rules in a trusted, signed profile bundle, verify the signature before constructing this verifier, and define a secure profile update/revocation process. A profile match is therefore verified relative to the caller-supplied rule set, not a standalone hardware attestation.

`IAndroidBootIdentitySource` is an adapter contract only in this increment. A production Android property-service reader is not yet implemented. The tests use fake device-tree and boot-property sources to validate exact matching, property conflicts, missing evidence, unknown devices, ambiguous profiles and source errors. CMake and Soong declarations are source-only; no build or test execution is claimed.

## Android boot-property identity source 0.1

`AndroidPropertyBootIdentitySource` reads a fixed allowlist of four non-serial properties: `ro.product.manufacturer`, `ro.product.model`, `ro.product.device` and `ro.hardware`. It rejects missing, empty, oversized or control-character-containing values. It does not collect serial numbers, IMEIs, MAC addresses or other user/device tracking identifiers.

`BionicSystemPropertyReader` is the Android-only adapter using Bionic's system property API. The value-normalization adapter is host-testable through an injected property reader; its fake-reader tests cover valid values and missing/malformed values. The Bionic translation unit is included in Soong but intentionally excluded from host CMake. The properties are runtime evidence, not hardware attestation: profile matching and authenticated profile distribution remain necessary. Android property API compatibility and recovery integration have not been built or run.


## Signed profile payload decoder 0.1

`SignedDeviceProfilePayloadDecoder` accepts only a `VerifiedDeviceProfilePayload`, which can be created by the signature verifier after a trusted-key Ed25519 check. It decodes a bounded canonical binary format: magic `AZPF`, version 1, a big-endian profile count, then eleven length-prefixed printable-ASCII fields in a fixed order per profile. Empty/oversized fields, truncated records, unsupported versions, duplicate profile references, duplicate device-tree compatible identifiers, excessive counts and trailing bytes are rejected.

`SignedProfileBoundDeviceIdentityVerifier` wires the authenticated payload decoder directly into cross-source device identity reconciliation. It does not accept a caller-provided unsigned rule vector. The older `ProfileBoundDeviceIdentityVerifier` remains available for isolated host tests and transitional integrations; production wiring should use the signed-payload verifier only.

This is a first strict format, not yet a complete profile distribution system. Canonical signing tools, key provisioning/rotation, rollback protection, official Ed25519 test vectors, profile lifecycle management, and full Android recovery build/test validation remain pending.


## Signed profile trust store 0.1

`ProfileTrustStore` accepts a trust-store update only when its Ed25519 signature verifies under a separately pinned 32-byte root public key. The canonical signed message is domain-separated (`ADAMZ_PROFILE_TRUST_STORE_V1`) and covers the monotonically increasing sequence number, complete ordered key list, and complete permanent-revocation history. The exact root signature is stored with the snapshot and verified again on every `Load`, so editing keys or revocation history invalidates the persisted snapshot. Updates are bounded to 256 profile keys and 64-byte signatures.

The store rejects stale/replayed sequence numbers, duplicate key IDs, duplicate public keys, malformed keys, revoked-key resurrection, and removal of a previously trusted key unless that key is explicitly marked permanently revoked. Revocation history is carried forward across updates. Persistence is injected through `IProfileTrustStorePersistence`; commits must atomically compare the expected previous sequence and replace the full state. A failed load or commit fails closed.

**Important limitations:** this increment supplies the trust-store policy engine and persistence contract, not a production persistence backend. The first trust-store state must be provisioned out-of-band and authenticated by the product release process. The monotonic sequence is only rollback-resistant if the persistence backend anchors it in storage that an attacker cannot roll back (for example, a hardware-backed monotonic service or a suitably protected recovery-owned store). A normal file implementation alone cannot provide that guarantee. Root-key rotation is not implemented; it requires a separately designed root-transition protocol. Host policy tests use in-memory persistence and a fake anchor; separate POSIX adapter tests cover file load/commit/reload behavior, but neither provides production hardware-backed rollback resistance.


## POSIX trust-store persistence adapter 0.1

`PosixProfileTrustStorePersistence` adds a bounded binary file backend relative to a trusted, pre-opened directory descriptor. It rejects path separators in the state filename, opens state and lock files with `O_NOFOLLOW`, requires a regular single-link state file with restrictive permissions, caps the serialized file at 512 KiB, verifies a SHA-256 corruption checksum, and uses an exclusive advisory lock for compare-and-swap commits. Updates are written to a same-directory temporary file, fsynced, atomically renamed, and followed by a directory fsync.

The backend never opens a caller-provided path and does not create or select the trust directory. Recovery startup must open and permission that directory securely. The checksum detects accidental corruption; the root signature, checked by `ProfileTrustStore::Load`, authenticates the complete persisted snapshot against malicious edits. This still **does not provide anti-rollback**: an attacker able to restore an older valid signed snapshot can replay it unless the accepted sequence is anchored in hardware-backed or otherwise rollback-resistant storage. `IMonotonicSequenceAnchor` is now a mandatory trust-store dependency. It exposes a protected read and atomic compare-and-advance operation. Loads reject snapshots older than the anchor and reconcile a verified newer signed snapshot after a crash between file commit and counter advance. Updates advance the anchor after durable persistence and fail closed if that operation fails. This is only the platform abstraction and ordering policy; no hardware-specific implementation is included. Production still requires a non-resettable hardware/platform backend, secure directory provisioning and signed initial provisioning.


## Android recovery monotonic anchor adapter 0.1

`AndroidRecoveryMonotonicAnchor` adapts the trust-store sequence-anchor interface to an injected `IAndroidSecureCounterService`. It forwards reads and atomic compare-and-advance requests, rejects non-increasing advance requests, preserves compare-and-swap conflicts as an explicit false result, and propagates secure-service errors. A zero counter value is allowed as an unprovisioned state; trust-store provisioning policy remains responsible for deciding whether it is acceptable.

This is an integration contract, not a hardware implementation or a hardware qualification. Product integration must supply a reviewed service whose counter is genuinely rollback-resistant, survives the recovery reboot/reflash and reset scenarios in the product threat model, and provides atomic compare-and-advance across concurrent callers. Ordinary files, writable partitions, Android properties, timestamps, and software counters are not acceptable substitutes. If no qualified service is available, the trust store must not be enabled for security decisions. The fake service tests validate adapter forwarding and error handling only; they do not demonstrate hardware security.


## Signed Android secure-counter provider qualification 0.1

`AndroidSecureCounterQualification` verifies a provider-evidence statement signed by a pinned Ed25519 qualification key. The canonical message is domain-separated and binds the signing key ID, exact provider ID, exact provider version, security-domain identifier and guarantee bitset. Policy requires exact provider/version/domain matches and the required guarantees: persistence across reboot and recovery reflash, atomic compare-and-advance, and access control. Unknown guarantee bits, malformed tokens, invalid policy, mismatched identity/domain, missing guarantees and invalid signatures fail closed.

This is a signed qualification-evidence verifier, not hardware attestation by itself. The signing key must be provisioned through a trusted product release process, and the signer must be authorized to make these claims based on independent review and platform validation. The evidence format does not prove that a live service instance is the signed provider, nor does it establish resistance to factory reset unless the product explicitly validates and extends the threat model. Runtime service binding, key lifecycle, revocation, secure provisioning and actual hardware validation remain release blockers. Tests use a fake signature verifier and do not validate Ed25519 or hardware properties.


## Android boot-control metadata discovery 0.2

`ParseBootloaderControlV1` parses the packed 32-byte AOSP `bootloader_control` v1 record: four-byte active slot suffix (stored as `_a` through `_d`, NUL-terminated), magic/version, packed slot-count and recovery-tries fields, four packed slot metadata entries, reserved bits/bytes, and the CRC32 over the first 28 bytes. It rejects malformed lengths, unsupported versions, invalid slot counts, nonzero reserved fields, CRC mismatches, and an active slot marked unbootable or verity-corrupted. The parser decodes one-to-four slot records. Discovery revalidates the supplied topology against the current catalog, then requires the boot-control slot count and active suffix to match the verified two-, three- or four-slot declaration.

`BootControlMetadataDiscovery` consumes an injected read-only source and ties the parsed record to the exact verified hardware identity and partition-catalog generation. It checks the claimed byte range against the catalogued source partition and requires the bootloader active slot to agree with the revalidated topology, including every declared slotted partition peer. The returned record retains source partition, offset and evidence reference.

This is a parser and evidence-consistency layer, not a block-device reader. A device adapter must determine whether the platform uses this AOSP format, locate the correct metadata region and read it without mutation. A/B implementations are not required to use `bootloader_control`; unsupported/vendor-specific layouts must be handled by a separate reviewed adapter, not guessed. This code does not write boot-control metadata, change slots, mark slots successful, decrement tries or initiate updates. Tests use synthetic fixtures; no AOSP fixture differential, host test execution or device validation is claimed.


## Authenticated profile-bound boot-control source 0.2

`ProfiledBootControlMetadataSource` now accepts a `VerifiedDeviceProfilePayload` directly rather than a caller-constructed region descriptor. At read time it decodes AZPF v2, selects exactly one descriptor matching both the verified catalog hardware ID and the explicitly expected profile reference, and rejects missing or ambiguous matches. AZPF v1 remains identity-only and cannot supply boot-control metadata. The source then validates the exact 32-byte region, partition bounds, catalog generation and opaque verified mapping before calling the injected read-only reader. No raw path is accepted.

This closes the previous API-level gap where an arbitrary caller could construct a descriptor that merely looked profile-backed. It does not establish that a profile author's offset is correct, the source adapter delegates block access to the POSIX read-only reader described below. The payload must remain alive for the source object's lifetime. Tests now use a signature-verifier fixture and cover profile/hardware mismatch, v1 rejection, stale mapping, short read and reader failure. CMake and Soong targets are declared; compilation and execution remain pending.

## POSIX read-only block-region reader 0.1

`PosixReadOnlyPartitionRegionReader` resolves opaque references only through a privileged `IVerifiedBlockDeviceResolver`. The resolver returns a direct child node under `/dev/block`, expected major/minor and exact byte capacity from the verified mapping probe. The reader opens `/dev` and `block` as directories with `O_NOFOLLOW`, then opens only the direct child with `O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK`. It verifies the opened descriptor is a block device with the expected major/minor, checks exact capacity using `BLKGETSIZE64`, bounds reads to 4096 bytes and uses `pread` loops. It has no write, mount or slot-switch operation.

The resolver is security-critical and must issue references only from the current verified mapping. This reader does not authenticate the resolver, prove the signed profile offset is correct, or prevent concurrent external block-device changes. Tests cover resolver errors, malformed paths, range limits and fail-closed node opening. Successful block-device reads require controlled Android hardware testing. CMake and Soong declarations are source-only and have not been built or run.

## Current-catalog verified block-device resolver 0.1

`CurrentCatalogBlockDeviceResolver` takes a fresh catalog snapshot for every request, obtains mapping evidence for that exact generation, validates it with `PartitionMappingVerifier`, and passes only the verified mapping object to a trusted node-source interface. Unknown references, stale or malformed evidence, provider errors, ambiguous matches and capacity mismatches fail closed. The reader independently checks the opened node's block type, major/minor and capacity.

The mapping-evidence and node-source providers remain trusted platform interfaces. Concrete kernel/device-mapper probing, provider authenticity and controlled Android hardware validation remain pending. Tests use fakes; no build or test execution is claimed.

## POSIX Linux block mapping probe 0.1

`PosixLinuxBlockMappingProbe` scans `/sys/block` for catalog-matching PARTNAME values and device-mapper names from `dm/name`. It reads `dev`, `size`, and `DEVNAME`, validates bounded numeric values and safe node names, checks exact catalog capacity, and issues generation-scoped opaque references from the major/minor pair. Before returning `/dev/block/DEVNAME`, it rescans sysfs and requires the logical name, major/minor, node name, and capacity to remain unchanged. It never opens `/dev`; the downstream reader independently verifies the opened block node.

The probe follows kernel-owned top-level `/sys/block` links but opens attributes without following links. Vendor-specific aliases, provider authenticity, and controlled Android validation remain pending. Fixture tests cover device-mapper naming, reference resolution, stale generation, and changed capacity. Build/test declarations are source-only; no compile or hardware run is claimed.


### Linux block-mapping probe sysfs compatibility hardening 0.2

The scanner now treats the top-level /sys/block entries and the per-disk partition links according to their common Linux sysfs layout: top-level block entries are followed as kernel-owned links, and child entries are followed only after validating a single safe name. A child is processed as a partition only when its opened target contains the sysfs partition attribute; helper directories such as holders, slaves, queue and dm are not misclassified as partitions. Attribute files themselves remain opened with O_NOFOLLOW. Major/minor and sector-count parsing now accepts decimal digits only and checks conversion bounds.

The fixture suite now covers both a device-mapper logical partition and a physical-disk partition exposed through a sysfs-style child symlink, while ensuring an unrelated helper directory is skipped. This remains source-only: no compile, automated test execution, or Android hardware validation is claimed. Sysfs is kernel-provided evidence, not cryptographic attestation; the resolver and read-only block reader remain required downstream checks.


## Verified device discovery pipeline 0.1

`VerifiedDeviceDiscoveryService` coordinates the existing read-only discovery layers into one generation-bound result. It refreshes the partition catalog through `PartitionDiscoveryService`, requires a verified hardware identity, obtains live mapping evidence for that exact snapshot and validates it with `PartitionMappingVerifier`, then obtains slot-topology evidence and validates it with `SlotTopologyVerifier`. Before returning, it re-reads the catalog without mutating it and rejects the result if another discovery replaced the catalog while probes were running. Any failed stage returns an error and no new verified session object.

The service does not itself attest providers, authenticate sysfs, prove topology evidence is truthful, read boot-control metadata, or authorize writes. The mapping and topology sources remain privileged platform adapters whose correctness must be independently reviewed. A successful result is a consistent metadata snapshot for one catalog generation, not a production hardware trust boundary. CMake and Soong test declarations are present; compilation and execution remain pending.


### Boot-control metadata integrated discovery 0.2

VerifiedDeviceDiscoveryService now includes parsed boot-control metadata in the same discovery result for A/B, Virtual A/B and multi-slot devices. Such devices fail closed if no boot-control source is supplied, if the source read fails, or if the bootloader record disagrees with the verified slot topology. Non-A/B devices leave the optional boot-control result empty.

The source interface receives the exact current PartitionCatalogSnapshot and the verified mappings from that discovery run. ProfiledBootControlMetadataSource was changed to consume this live context rather than retaining a catalog/mapping snapshot in its constructor; this prevents a source created for an earlier generation from being accidentally reused after rediscovery. Its metadata region remains selected from an authenticated AZPF v2 profile and read only through an opaque verified mapping and injected read-only region reader.

Tests were updated for integrated success, missing source, source failure, CRC/active-slot validation and per-call generation binding. This remains source-level work: no compile, test execution or device validation is claimed.


### Device Compatibility Assessment 0.1

Added a pure assessment layer over one VerifiedDeviceDiscovery snapshot. It reports read-only readiness for verified identity, partition inventory, complete generation-bound mappings, slot topology and boot-control metadata. It marks incomplete mappings as unknown, missing boot-control metadata on A/B-like devices as blocked, and dynamic-partition inspection as unknown until validated liblp results are explicitly attached to discovery. Mount, write, flash and format are always blocked in this version because discovery is not a production operation adapter or authorization grant. The report always sets destructive_operations_permitted to false. Assessment is informational and must never be used as a substitute for operation preflight, scoped approval or the partition safety guard.


## Live Linux recovery discovery composition 0.1

`LiveLinuxDeviceDiscovery` is the recovery-side composition root for live kernel partition discovery. It owns a fresh POSIX `/sys/block` inventory reader, the Linux partition provider, the partition catalog, the current Linux block-mapping probe, and the verified discovery service. Every call to `Discover()` refreshes the catalog and re-reads mapping evidence; the verified service binds the result to one catalog generation and rejects changes during the scan.

The stack deliberately requires an independently verified identity source and a separately reviewed slot-topology evidence source. It does not infer identity from block names, infer A/B from missing suffixes, or treat profile declarations as runtime observations. An optional authenticated boot-control metadata source can be supplied. The same mapping probe is exposed for a `CurrentCatalogBlockDeviceResolver`, which must still resolve only against the current catalog. The inventory and mapping adapters are read-only and do not open or write block devices.

This is a concrete runtime composition layer, not proof of successful hardware operation. The Android recovery build and a physical-device run are still required to validate sysfs behavior, the platform identity source, slot evidence source, mapper relationships and device-specific profile data.


### Live /dev block-node identity verification 0.2

`PosixLinuxBlockMappingProbe` no longer treats a matching sysfs `DEVNAME` as sufficient to return a canonical device-node path. After rescanning `/sys/block` and confirming the same catalog generation, logical name, major/minor, node name and capacity, it asks an injected `IBlockDeviceNodeInspector` to inspect the exact `/dev/block/DEVNAME` path. The production POSIX inspector uses `stat(2)` (following the kernel-managed `/dev/block` symlink) and requires a block-special file whose `st_rdev` major/minor exactly match the live sysfs record. It does not open the node; the downstream read-only region reader still independently opens and verifies the descriptor and capacity.

The inspector is injectable for host tests. Tests cover matching nodes, a path resolving to a non-block file, and a block node with mismatched major/minor. This closes a path-identity gap between sysfs mapping evidence and the node handed to the read-only reader. It does not authenticate sysfs or `/dev`, prove resistance to a privileged attacker changing nodes concurrently, or enable writes. Android Soong and physical-device validation remain outstanding.


### Partition backup read admission and teardown

`VerifiedCatalogBackupPartitionSource` requires a shared
`PartitionReadOperationGate` supplied by the device runtime. Both catalog
snapshots and block-region reads hold a lease. Before a device adapter closes
or releases the underlying partition reader, it must call
`CloseAndDrainReads(timeout)`. This first rejects new snapshots/reads and
then waits for all existing leases. If the timeout expires, admission remains
closed and the device resources must remain pinned; retry the drain after the
outstanding operation exits. Call `ResumeReads()` only after the same
verified partition resources are ready again. The universal source exposes
this lifecycle boundary but does not assume a particular kernel, block-device
or mount API; the device profile/runtime must wire it to its actual teardown
path. This host-testable gate is not by itself proof of hardware adapter
quiescence.


### Required device-port wiring for partition read draining

VerifiedCatalogBackupPartitionSource requires a shared PartitionReadOperationGate. Its Snapshot() and Read() calls retain leases for their complete execution. The production implementation of IBackupVerifiedMountSource must receive that same gate (or a stable reference to the partition source) and implement the lifecycle as follows:

1. After the partition reader and its verified block-device handles are ready, call ResumeReads() before admitting backup operations.
2. In QuiesceVerifiedMount(), call CloseAndDrainReads(timeout) before returning success.
3. If draining times out, return failure and keep the reader, block-device handles, and mount pinned. Do not close or replace them.
4. After a later successful retry and confirmed teardown, keep the gate closed. Reopen it only after a subsequent mount has revalidated and reacquired the exact partition resources.

The host source test now blocks a real region read, attempts a timed drain, checks that new snapshots are rejected, releases the in-flight read, and confirms that retry succeeds. This validates the generic lease/drain contract; it does not replace the required concrete device-port integration or hardware testing.
