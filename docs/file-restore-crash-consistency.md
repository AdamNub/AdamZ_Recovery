# File Restore Crash-Consistency Design

Status: **The POSIX implementation includes a checksummed v2 transaction journal and an explicit pending-transaction recovery entry point. Restore remains disabled unless an exact enablement policy qualifies the backup/target pair; production filesystem qualification and power-loss validation are still pending.**

## Private staging namespace boundary

The restore service no longer creates its staging directory under the user-visible target root. It obtains a `FileRestoreStagingHandle` from `IFileRestoreStagingProvider`, then independently verifies that the opened staging directory is a distinct directory inode on the same filesystem as the already-open target root, owned by the effective service UID, and mode 0700. The provider must additionally attest that the namespace is private from untrusted writers and retain its lease for the operation. The final no-replace rename is descriptor-relative from that namespace into the target root. Cleanup and stale-stage scans are confined to the private namespace.

This interface is a trust boundary, not proof that a production provider exists. A same-UID privileged process is part of the trusted computing base; mode 0700 alone cannot isolate mutually untrusted processes sharing that UID. The production provider must establish process/namespace isolation or equivalent access control and qualify same-filesystem atomic rename semantics. Until then restore remains disabled.

## Existing publication behavior

The POSIX file restore service validates the manifest and exact approval scope, verifies archive content, extracts through descriptor-relative no-follow operations into a private staging directory, syncs staged files/directories, and publishes with an atomic no-replace rename. It then syncs the target root and verifies/finalizes the published root directory ownership and mode.

The publication boundary is important: before rename, the operation owns a private staging tree that can be removed on failure. After rename, the complete payload is visible under its final name. A failure or power loss after rename must not be treated as an ordinary pre-publication failure, and cleanup must never guess that it is safe to delete the final directory.

## Required transaction states

The current implementation uses a v2 journal to record durable publish intent, target identity, final name, and—after the private stage is opened—its device/inode identity. Recovery infers the pre- or post-publication state from the recorded identity and descriptor-relative name checks. It does not persist a separate marker for every conceptual phase below; finalization is deliberately idempotent. The state model is:

1. **Preparing** — a private staging directory is being populated. It is not visible under the final name.
2. **Prepared** — every payload digest and metadata operation has passed; staged files and directories have been synced.
3. **Publish intent durable** — a transaction record identifying the exact stage name, final name, transaction ID, and expected directory identity has been written and synced before rename.
4. **Published** — atomic no-replace rename succeeded; the target root directory has been synced.
5. **Finalized** — final root ownership/mode verification has passed and the root directory has been synced.
6. **Committed** — the transaction record has been durably retired and the target root synced again.

The v2 record is created exclusively in the verified private staging namespace with descriptor-relative no-follow operations and fsync ordering. Its checksum, version, bounded names, target device/inode, opaque filesystem identity, and stage device/inode are validated during recovery. If power loss interrupts the second fixed-size journal append, recovery may use the first complete record only when it validates and the matching stage is still empty (or absent); it then removes only that empty stage and journal. Any other truncated, malformed, or ambiguous journal is preserved and fails closed. It is not placed inside user-restored content. The active operation also checks the process-local mount generation, but that generation is not serialized as persistent identity. After restart, recovery requires independently re-obtained filesystem identity plus root device/inode evidence bound to the opened descriptor. If that identity cannot be proven, the journal is preserved and recovery fails closed.

## Production mount-identity verifier requirements

The generic storage broker accepts a persistent identity only through an injected platform verifier. That verifier is a trust boundary, not a convenience check. A production implementation must:

- derive filesystem identity from a platform source whose authenticity and stability are qualified for the target recovery environment;
- bind the supplied filesystem identity and root device/inode tuple to the exact already-open directory descriptor and its currently mounted filesystem;
- establish that the identity can be re-obtained and compared after process restart, including remount and reboot cases;
- reject ambiguous, absent, duplicated, stale, or unsupported identity evidence without falling back to a path string or process-local mount generation;
- document filesystem-specific behavior for UUID availability, inode stability, bind mounts, device-mapper layers, removable media, and filesystem repair/reformat;
- expose unsupported filesystems as unsupported rather than treating `st_dev`, `st_ino`, a mount ID, or `/proc/self/mountinfo` alone as proof of restart-stable identity.

Linux `statx` mount IDs and `/proc/self/mountinfo` describe the current mount namespace; they are not, by themselves, persistent filesystem identities across reboot. A raw block-device identifier or filesystem UUID is also insufficient unless the platform adapter proves its association with the exact directory descriptor and handles duplicate/cloned identifiers safely. Fixture verifiers may test the interface contract but do not qualify a production filesystem or mount adapter.

The verifier must remain in a platform adapter. The universal storage broker must not contain device-specific paths, partition names, filesystem assumptions, or a guessed UUID strategy. Until a production adapter and its supported-filesystem qualification tests exist, persistent identity is unavailable and file-restore crash recovery remains disabled.

## Recovery rules

On startup or before another restore operation, recovery must first verify the exact backup manifest and content, compute its canonical fingerprint, obtain its destination identity, and pass the target-specific enablement policy. It must then require a restart-stable `StorageMountIdentity` whose filesystem identity and root device/inode match the already-open descriptor, acquire the same target-directory inode lock, and inspect only v2 transaction records bound to that exact filesystem identity. The public recovery entry point requires the backup reference and performs the same enablement checks; it cannot reconcile journals on a target-only request.

- Preparing/Prepared with the original private stage still present and no final publication: remove only the verified owned stage using descriptor-relative no-follow cleanup.
- Publish intent with stage present and final absent: publication did not complete; safely retire the intent and clean the stage.
- Publish intent with final present: verify the final directory inode matches the recorded stage inode, verify the stable filesystem/root identity and current mount registration, then complete only idempotent finalization steps. Treat the old process-local generation as diagnostic context, not proof of post-restart identity.
- Published/Finalized with matching inode: finish syncing and retire the transaction record.
- Any mismatch, duplicate, malformed record, unexpected inode, changed mount generation, or ambiguous state: fail closed, preserve both data and evidence, report recovery-required, and require explicit operator review. Never recursively delete an ambiguous final directory.
- A missing record with a final directory present is not evidence that the directory belongs to an interrupted restore.

## Durability ordering

The implementation must explicitly document and test the order of:

1. fsync each file after payload and metadata;
2. fsync directories after children and metadata;
3. fsync the staging root;
4. durably create and fsync transaction intent;
5. atomic no-replace rename;
6. fsync target root;
7. finalize root ownership/mode and fsync the published root;
8. fsync target root;
9. retire transaction record and fsync its parent.

Filesystem support for required directory fsync, atomic no-replace rename, locking, and durable record operations must be probed/qualified. Unsupported semantics must disable restore rather than silently weakening guarantees.

## Security requirements

- All names are validated single components and all traversal remains descriptor-relative with O_NOFOLLOW.
- Transaction IDs use a CSPRNG token provider; records are bounded, versioned, and reject trailing/duplicate fields. The record must be stored in a directory whose ownership and permissions are trusted for the target storage. Structural validation and inode/mount binding are mandatory; do not invent a custom MAC or cryptographic format. If the target filesystem cannot provide a trustworthy private journal namespace, restore stays disabled.
- A record is accepted only when its owner, mode, stable filesystem identity, target device/inode, stage/final names, and stage/final inode relationship match. Process-local mount generation remains a live-operation fence and is not serialized as restart identity. The implementation must define how stage device/inode identity is captured before rename and verified after rename, including filesystem-specific inode persistence assumptions.
- Recovery never trusts symlinks, hard-coded absolute paths, stale path strings, or user-controlled record contents.
- Concurrent restore/recovery uses the same already-open target-directory inode lock.
- Cleanup is limited to a verified private stage. Published user data is never automatically deleted by crash recovery.
- Approval is consumed once, before mutation; recovery of the same already-approved transaction must use the durable transaction identity and must not create a new restore authorization.
- Persistent records and diagnostics must not contain credentials or sensitive file contents.

## Required fault-injection tests

Host regression coverage currently exercises malformed and torn journals, filesystem-identity mismatch, published-stage inode finalization, empty unidentified stages, unsafe special entries, stale-stage preservation, and ensuring an unresolved recovery scan does not consume approval. This does not replace a testable transaction filesystem/operation seam or process-kill/power-loss testing at every durability boundary. The remaining qualification matrix includes:

- crash during file extraction and during directory metadata application;
- failure syncing a file, nested directory, and staging root;
- failure writing/syncing transaction intent;
- crash immediately before rename and immediately after rename;
- failure syncing target root after rename;
- crash/failure during ownership and mode finalization;
- crash after finalization but before record retirement;
- interruption immediately after journal unlink and parent-directory sync, verifying the published tree remains committed without a journal;
- stale/malformed/duplicate transaction records and unsafe symlink substitutions;
- mount-generation change during an active operation, stable filesystem-identity mismatch after restart, and inode mismatch during recovery;
- concurrent recovery/restore lock contention;
- retry after every recoverable interruption;
- ambiguous state preservation without deleting published data;
- replayed authorization not creating a second restore.

The tests must verify both filesystem contents and durable transaction-state outcomes. Ordinary unit tests that only simulate a returned error do not substitute for restart/power-loss ordering tests.

## Enablement gate

File/folder restore remains disabled until the implemented journal and recovery path pass the complete fault-injection suite, CI, Android Soong integration, production mount/filesystem qualification, and real target-filesystem power-loss validation. Source presence and fixture tests are not evidence of production durability or release approval.
