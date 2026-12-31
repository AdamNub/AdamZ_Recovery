# Production backup mount adapter contract

Status: requirements only. No production TWRP mount-source adapter or recovery bootstrap is implemented yet.

Adamz Recovery keeps mount handling universal. The backup core consumes
`IBackupVerifiedMountSource`; a recovery-port adapter implements that interface
and is the only layer permitted to interpret platform mount tables, volume
objects, block-device metadata, or recovery-specific partition state.

## Required operations

### AcquireVerifiedMount

For a configured TWRP mount point, the adapter must:

1. Resolve the mount point through the recovery's authoritative mounted-volume
   model, not by trusting the string or opening an arbitrary path.
2. Confirm the volume is currently mounted and that the requested mount point
   refers to the expected mounted filesystem root.
3. Open the root using descriptor-based, no-follow semantics and verify the
   opened descriptor still refers to that exact mount incarnation.
4. Return an owned root descriptor, opaque provider/location identifiers, and a
   nonzero generation that changes on every unmount/remount incarnation.
5. Return `kTargetNotFound` for unrelated/unmanaged mount points. Ambiguous,
   stale, unsupported, or inconsistent evidence must fail closed.
6. Populate `StorageMountIdentity` only if a separately qualified identity
   mechanism can re-establish the same filesystem and root identity after
   process restart/reboot. Otherwise return the empty/unknown identity.

A path-based `stat` followed by `open` is insufficient because the mount may
change between operations. The adapter must bind validation to the descriptor
it returns and account for mount namespace changes and bind mounts.

### QuiesceVerifiedMount

The adapter must stop admitting new source operations for the exact
(mount point, opaque location, generation) tuple and drain operations already
admitted. It must be idempotent, bounded by the supplied timeout, and return
failure on timeout. A timeout must leave the mount pinned so TWRP refuses the
unmount. The generic broker separately blocks new descriptor opens and drains
all outstanding descriptor leases after archive cleanup.

### Runtime bootstrap

The recovery port must construct and own the complete production object graph:
verified mount source, descriptor identity verifier (only if qualified),
BoringSSL-backed digest and archive-token providers, partition source,
approval gates, clock, and `BackupProductionRuntime`. All dependencies must
outlive the runtime. Initialization must complete before backup actions are
exposed; any missing provider or failed initialization leaves backup disabled.

The bootstrap must be isolated under the recovery-port integration layer. Do not
put TWRP classes, device names, partition paths, filesystem UUID assumptions,
or block-device naming rules into universal `platform/adamz` code.

## Required qualification tests

- Mount-point allowlist and unrelated-mount rejection.
- Symlink, path substitution, mount replacement, bind-mount, and namespace
  mismatch attacks.
- Descriptor-to-mounted-volume identity agreement under remount races.
- Generation changes on unmount/remount and stale-reference rejection.
- Source quiescence success, timeout, retry, and concurrent operations.
- Restart identity revalidation on each supported filesystem; cloned/duplicate
  identifiers and filesystem repair/reformat cases.
- Missing/ambiguous platform evidence fails closed.
- Runtime initialization failure at every dependency boundary leaves backup
  unavailable and does not leak callbacks, descriptors, or registrations.
- Device-side tests on each supported recovery/filesystem combination.

Host fixture tests validate interface plumbing only. They do not qualify a
production adapter or persistent filesystem identity. Until the recovery-port
adapter, bootstrap, CI, and device qualification exist, production backup
mount integration remains incomplete and restore stays disabled.
