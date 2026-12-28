# Adamz Device Framework

Universal device identity, compatibility and hardware abstraction contracts.

## Partition discovery catalog 0.1

`PartitionCatalog` accepts a provider-supplied partition snapshot only when the device identity is marked verified and complete, the snapshot has evidence, and each partition has bounded logical metadata and its own evidence reference. It rejects duplicate logical names, invalid identifiers, empty/oversized metadata, zero-sized partitions, contradictory writable/non-mountable flags, and replacement by a different hardware identity while a catalog is active.

The catalog provides a monotonically increasing in-process generation, snapshot listing, exact logical-name lookup and clearing. It deliberately stores no raw block-device paths and exposes no partition mutation API. The writable and mountable flags are discovery metadata, not authorization or proof of current device state. Every destructive operation must independently re-query identity and target mapping, perform preflight, and require scoped approval.

This is a host-side metadata catalog, not a hardware discovery backend. It does not scan sysfs, parse fstab, inspect GPT/MBR, resolve by-name symlinks, detect dynamic partition metadata, or verify physical block mappings. Those adapters and their device-specific evidence need separate implementation and validation.

## Partition mapping verifier 0.1

`PartitionMappingVerifier` checks provider-supplied mapping evidence against one exact partition-catalog snapshot. It requires a verified hardware identity, matching hardware ID, matching catalog generation, exact logical partition membership, exact size agreement, bounded opaque target references and evidence references. It rejects duplicate logical mappings and ambiguous cases where multiple logical partitions resolve to one target reference.

The output contains only opaque target references, logical names, sizes, generation and evidence references. Path-like strings and raw device paths are rejected by the reference syntax. A mapping is valid only relative to the snapshot generation used to verify it; callers must refresh and reverify after rediscovery or topology changes.

This is a consistency verifier, not a trusted hardware probe. It cannot prove that evidence is truthful, that an opaque target still points to the same kernel block device, or that the mapping is safe to write. No block-device open, ioctl, read, write, flash or erase operation exists here. Production integration must obtain evidence from a privileged, independently reviewed probe and revalidate immediately before each sensitive operation.

## Partition safety guard 0.1

`PartitionSafetyGuard` is a final metadata-and-approval gate for flash, wipe, format and restore requests. It requires a verified catalog identity to match a freshly queried identity, a mapping tied to the current catalog generation and exact logical target, matching partition capacity, a write-capable partition declaration, a bounded requested byte count, and (for format) a mountable partition declaration. It then consumes a one-time approval scoped to the exact caller, operation, logical target and parameter fingerprint before returning an opaque-target permit.

The guard does not execute operations, open block devices, or make a permit durable. Its returned permit is an in-process decision and must not be cached or reused after device topology changes. The caller must perform a fresh identity/mapping check immediately before dispatch and must pass the operation through the central coordinator. The current authorization registry is an in-memory baseline whose trusted-presence assertion is caller-supplied; it is not production-grade human authentication. This guard is therefore a host-testable safety layer, not a production security boundary on its own.

## Slot and dynamic partition topology verifier 0.1

`SlotTopologyVerifier` validates provider-supplied A/B topology against one exact verified partition catalog. It distinguishes non-A/B, A/B and Virtual A/B schemes; requires a/b active-slot identity for slotted devices; checks Virtual A/B metadata presence; and verifies that each declared slotted base has both corresponding catalog entries. It also validates dynamic partition group names, member uniqueness, catalog membership and aggregate declared member sizes against group capacity.

The result is tied to the catalog generation and retains the probe evidence reference. This verifier does not read boot-control metadata, inspect super metadata, parse retrofit dynamic-partition layouts, switch slots, create snapshots, merge snapshots, or write metadata. It cannot independently establish that a provider's probe is trustworthy. Actual slot state and dynamic metadata readers remain unimplemented and must be separately validated on representative devices before this result can authorize any operation.

## Logical partition metadata model validator 0.1

`LogicalMetadataValidator` validates a normalized, decoded metadata model against one verified partition-catalog snapshot. It checks hardware identity and generation binding, bounded geometry and redundant-copy offsets, metadata slot bounds, table counts, unique block-device/group/partition names, group references, catalog membership, contiguous logical extents, physical extent bounds, exact catalog size agreement, and per-group maximum capacity.

**Important scope:** this is not yet a binary Android `liblp` / super-metadata parser. The input model must be produced by a future independently reviewed decoder. The validator does not read block devices, parse raw metadata bytes, verify checksums or signatures, resolve physical device identity, or write metadata. Its geometry and extent checks are defensive consistency checks over supplied decoded fields, not proof that the source metadata is authentic. No slot switching, snapshot creation/merge, or metadata mutation is implemented.

## Logical partition metadata model validator 0.1

`LogicalMetadataValidator` validates a normalized, decoded metadata model against one verified partition-catalog snapshot. It checks hardware identity and generation binding, bounded geometry and redundant-copy offsets, metadata slot bounds, table counts, unique block-device/group/partition names, group references, catalog membership, contiguous logical extents, physical extent bounds, exact catalog size agreement, and per-group maximum capacity.

**Important scope:** this is not yet a binary Android `liblp` / super-metadata parser. The input model must be produced by a future independently reviewed decoder. The validator does not read block devices, parse raw metadata bytes, verify checksums or signatures, resolve physical device identity, or write metadata. Its geometry and extent checks are defensive consistency checks over supplied decoded fields, not proof that the source metadata is authentic. No slot switching, snapshot creation/merge, or metadata mutation is implemented.
