# File Restore Crash-Consistency Design

Status: **Design only; crash-recovery implementation and power-loss validation are pending. Restore remains disabled.**

## Existing publication behavior

The POSIX file restore service validates the manifest and exact approval scope, verifies archive content, extracts through descriptor-relative no-follow operations into a private staging directory, syncs staged files/directories, and publishes with an atomic no-replace rename. It then syncs the target root and verifies/finalizes the published root directory ownership and mode.

The publication boundary is important: before rename, the operation owns a private staging tree that can be removed on failure. After rename, the complete payload is visible under its final name. A failure or power loss after rename must not be treated as an ordinary pre-publication failure, and cleanup must never guess that it is safe to delete the final directory.

## Required transaction states

A future implementation must make these states explicit and recoverable:

1. **Preparing** — a private staging directory is being populated. It is not visible under the final name.
2. **Prepared** — every payload digest and metadata operation has passed; staged files and directories have been synced.
3. **Publish intent durable** — a transaction record identifying the exact stage name, final name, transaction ID, and expected directory identity has been written and synced before rename.
4. **Published** — atomic no-replace rename succeeded; the target root directory has been synced.
5. **Finalized** — final root ownership/mode verification has passed and the root directory has been synced.
6. **Committed** — the transaction record has been durably retired and the target root synced again.

The transaction record must be written in a private, reserved namespace using descriptor-relative no-follow operations, strict bounded parsing, exclusive creation, and fsync ordering. It must not be placed inside user-restored content. The record must bind to a stable target-filesystem identity and directory inode identity, not just a path string. The in-process mount generation is a concurrency fence for the active operation, but it is not automatically stable across process restart or reboot and must not be treated as a persistent filesystem identity. Recovery after restart must independently re-identify the mounted filesystem using qualified platform evidence (for example, a verified mount identity plus filesystem identity and root device/inode data). If that identity cannot be proven on a target filesystem, preserve the journal and fail closed; do not compare a stale process-local generation and assume equivalence.

## Recovery rules

On startup or before another restore operation, recovery must acquire the same target-directory inode lock and inspect only valid transaction records for that exact mounted target.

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
- A record is accepted only when its owner, mode, mount generation, root inode, stage/final names, and stage/final inode relationship match. The implementation must define how stage device/inode identity is captured before rename and verified after rename, including filesystem-specific inode persistence assumptions.
- Recovery never trusts symlinks, hard-coded absolute paths, stale path strings, or user-controlled record contents.
- Concurrent restore/recovery uses the same already-open target-directory inode lock.
- Cleanup is limited to a verified private stage. Published user data is never automatically deleted by crash recovery.
- Approval is consumed once, before mutation; recovery of the same already-approved transaction must use the durable transaction identity and must not create a new restore authorization.
- Persistent records and diagnostics must not contain credentials or sensitive file contents.

## Required fault-injection tests

A testable transaction filesystem/operation seam is required so tests can simulate process termination or I/O failure at every durability boundary. At minimum test:

- crash during file extraction and during directory metadata application;
- failure syncing a file, nested directory, and staging root;
- failure writing/syncing transaction intent;
- crash immediately before rename and immediately after rename;
- failure syncing target root after rename;
- crash/failure during ownership and mode finalization;
- crash after finalization but before record retirement;
- crash after record unlink but before parent-directory sync;
- stale/malformed/duplicate transaction records and unsafe symlink substitutions;
- mount-generation change during an active operation, stable filesystem-identity mismatch after restart, and inode mismatch during recovery;
- concurrent recovery/restore lock contention;
- retry after every recoverable interruption;
- ambiguous state preservation without deleting published data;
- replayed authorization not creating a second restore.

The tests must verify both filesystem contents and durable transaction-state outcomes. Ordinary unit tests that only simulate a returned error do not substitute for restart/power-loss ordering tests.

## Enablement gate

File/folder restore remains disabled until the transaction record, startup recovery coordinator, filesystem qualification, fault-injection tests, CI, Android Soong integration, and real target-filesystem power-loss validation all pass. This design document is not evidence that any of these mechanisms are implemented.
