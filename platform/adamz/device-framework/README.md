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
