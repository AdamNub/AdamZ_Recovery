# Adamz Boot Diagnostics

This module provides device-independent diagnostics primitives for recovery and
previous-boot failure investigation.

## Implemented components

- `BootDiagnosticsRecorder`: session-scoped, sequenced metadata events.
- `PosixBootDiagnosticsStore`: checksummed records, owner-only files, a
  bounded event journal with whole-record oldest-first retention and bounded
  recent-event retrieval. It shares recovery archive capacity with pstore and
  imported ROM records through `PosixDiagnosticsRetentionManager`.

- `PosixRomDiagnosticImporter`: validates ROM-side AZDR spool files from a
  caller-supplied trusted mount, serializes with the ROM spool lock, commits
  through a durable idempotent sink, and deletes each source only after the
  sink acknowledges success. The source spool has a separate 2 MiB bound.
- `RecoveryDiagnosticsRuntime`: optionally imports the previous Android ROM spool during recovery startup after the recovery archive is initialized, when a verified adapter supplies the mounted spool path and expected owner UID. Import outcome and counts are exposed in the startup report.
- `PosixRomDiagnosticArchiveReader`: bounded, lock-coordinated search and retrieval of complete imported AZDR records by ROM install, boot session, fingerprint, source, type, timestamp and text.
- `PosixRomDiagnosticArchiveSink`: preserves complete AZDR records in the
  recovery archive using owner-only files, a shared archive lock, atomic
  no-overwrite publication, idempotent record IDs and crash reconciliation
  for both pre-publication and link-before-cleanup interruption. It reserves
  shared recovery archive capacity before publishing. It is wired into the
  generic startup hook when the verified adapter provides the ROM spool.
- `PosixDiagnosticsRetentionManager`: enforces the shared 2 MiB recovery
  archive budget across complete event frames, pstore snapshots and imported
  AZDR records, evicting the oldest whole records before reserving capacity.
- `PosixPstoreCollector`: copies known Linux pstore/ramoops record files into
  an already-mounted private archive directory.
- `DiagnosticLogQuery` and `DiagnosticLogService`: bounded severity/source/
  session/time/text filtering and a UI-neutral read/export facade.
- `ExportDiagnosticEventsJson`: bounded JSON export with sensitive-value
  redaction enabled by default.
- `DiagnosticViewerPresenter`: host-tested viewer presentation model for
  bounded rows, event details, selection validation and explicitly confirmed
  export requests.
- `recovery_diagnostics_lifecycle.h`: one-shot, non-device-specific C ABI hook for TWRP startup.
- `RecoveryDiagnosticsRuntime`: composition root which owns the store, recorder,
  pstore collector, startup coordinator, and optional ROM importer; the device
  adapter supplies verified mounted paths, expected ROM spool owner UID and clock.
- `RecoveryDiagnosticsStartup`: coordinates persistent-store initialization,
  recovery session creation, a startup event and initial pstore capture.

## Trusted ROM identity input

`PosixRomDiagnosticsIdentityProvider` reads a pre-provisioned install ID from a caller-supplied trusted file and the current Linux boot UUID from a caller-supplied kernel interface. Both inputs are opened with no-follow semantics and checked for regular-file type, separately configured expected owners, single-link identity, bounded size and safe permissions; the install ID additionally requires owner-only permissions. A separate platform adapter supplies the build fingerprint. The provider does not create or authenticate install IDs: a trusted installer must provision the file, and a verified device adapter must select its path and expected owner. A fingerprint alone is never accepted as install identity.

## Persistent store and retrieval

The recovery archive has a shared 2 MiB budget coordinated by
`PosixDiagnosticsRetentionManager` under the single
`boot-diagnostics.lock`. It accounts for complete event-journal frames,
pstore snapshot files and imported AZDR ROM records. Before a writer publishes
a new record, it reserves room by evicting the minimum number of oldest
complete records needed. Event frames are compacted into a synced temporary
file and atomically renamed while preserving original append order; pstore
and AZDR files are removed only after inode identity and ownership checks.
No committed record is truncated. The manager bounds its scan to 4,096
complete archive records (including journal frames); an over-limit or
malformed archive fails closed without evicting records. Pstore snapshot files
are also capped at 512 KiB each, matching the collector's capture limit;
oversized files fail closed and are preserved rather than being treated as
valid eviction candidates. Startup reconciliation
removes only verified stale compaction temporaries.

The installed-ROM staging spool has its own 2 MiB bound and evicts whole
AZDR records oldest-first. Boot lifecycle markers (`boot_start`, `boot_complete`,
and `boot_failure`) are protected from retention eviction; if protected records
alone exceed a configured budget, the writer fails closed rather than deleting
the markers. The recovery archive has a separate 2 MiB bound.
Recovery startup performs a cross-pool reconciliation pass under both
inter-process locks, using the fixed spool-then-archive lock order. The
coordinator enforces the 4 MiB combined ceiling and the 2 MiB per-pool ceilings
by selecting complete evictable records in global timestamp order. During import, the archive sink now reserves capacity across both pools
before publication while protecting the source record until the durable archive
commit completes. Pstore capture uses the same spool-then-archive lock order and
global reservation. ROM spool appends reserve local capacity before publication,
so the physical 2 MiB spool limit is not exceeded during a write.

Shared cross-OS coordination: `PosixRomDiagnosticSpool::ConfigureSharedRetention`
accepts a verified recovery-archive path and expected archive owner UID. When
both pools are mounted and accessible to the ROM process, every spool append
reserves capacity by calling `MakeRoomGlobalLocked` under the fixed
spool-then-archive lock order, so the globally oldest complete record is
evicted across both pools (4 MiB combined, 2 MiB per pool) before publication.
The ROM agent accepts `--recovery-archive` and `--recovery-archive-uid` for
this handoff. When the recovery archive is not mounted, the local 2 MiB spool
bound still preserves the physical 4 MiB ceiling; an accessible but invalid
archive fails closed. Unknown private files in either pool are counted toward
the budget as non-evictable entries, and lifecycle markers are protected.
Timestamps, boot-session IDs, sequence numbers and checksums are preserved
for retained records. The UI must disclose that oldest diagnostics may be
removed as new records arrive; this coordination still requires Android
SELinux and device-level qualification before production enablement.

The event journal repairs only an incomplete final frame at EOF; a complete
frame with a checksum failure always fails closed. Recent retrieval is capped
at 4,096 complete events. The event reader revalidates owner, single-link regular-file type
and restrictive permissions before reading. The AZDR archive reader applies
the same checks, validates the envelope checksum and filename/record identity,
and serializes reads with archive writers. It returns complete records; UI and
export layers must still apply privacy policy before exposing payload bytes.

## Filtering and search

Queries support severity (exact or minimum), source, exact boot-session ID,
inclusive timestamp bounds, and case-insensitive ASCII substring matching
across session ID, event code and summary. Filters are conjunctive, input
order is preserved, and the result limit is bounded. `DiagnosticLogService`
reads the full retained journal (up to 4,096 complete events via
`PosixBootDiagnosticsStore::ReadAll`) **before** applying filters, so older
matching records are still searchable beyond any recent-event window.
`LogsCenterPresenter` exposes the Logs Center presets (all, errors/critical,
ROM failures, boot sessions, text search) used by the `adamz_logs` TWRP page
added in `ui/adamz/patches/0007-adamz-logs-center.patch`.

## Controlled export and viewer presentation

JSON export is bounded by event count (default 1,000) and output bytes
(default 256 KiB); it emits only complete events and escapes JSON control
characters. Sensitive key/value pairs such as passwords, tokens, secrets,
authorization credentials, cookies, private keys and API keys are redacted by
default through `RedactDiagnosticText`, applied to both export and viewer rows
/details. The viewer presenter requires explicit caller confirmation before
returning export data. `PosixDiagnosticExportWriter` publishes redacted JSON
atomically to a caller-supplied, owner-private destination directory with
`0600` permissions, never overwriting an existing export; a trusted UI may
then hand the path to the platform share sheet. No upload or network
transmission is performed.

Imported ROM records support bounded metadata-only JSON export after
explicit confirmation. It includes record/session identifiers, timestamp,
sequence, type, source and payload byte count, but deliberately omits raw
payload bytes, build fingerprint and ROM install ID. The viewer may display a
bounded best-effort redacted payload for investigation; it neutralizes control
bytes and masks common credential, device-identity, email, MAC, IP and
phone-like patterns. This heuristic is not a proof of anonymization and may
miss sensitive formats or redact ordinary diagnostic values. The UI labels
the content as best-effort redacted. Raw ROM payload export remains disabled;
metadata-only export does not include payload bytes.

## Pstore capture contract

The caller supplies both directories. A typical Linux pstore source is
`/sys/fs/pstore`; the destination must be a trusted directory on a persistent
filesystem that recovery has already mounted and verified. This module does
not mount partitions, select a partition, or create a persistent filesystem.

The collector recognizes `console-ramoops*`, `dmesg-ramoops*`,
`pmsg-ramoops*`, `ftrace-ramoops*`, and `dmesg-erst*` records. It opens
entries without following symlinks, accepts regular files only, and copies at
most 16 records, 512 KiB per record and 2 MiB per capture. Snapshots are
published using temporary files, fsync and no-overwrite linking. Temporary
names carry the capture timestamp, source identity and expected byte count;
startup reconciliation publishes a complete synced temporary snapshot after
a crash, removes incomplete/legacy temporary files, and verifies inode
identity when a crash occurred after final linking. Source pstore records are
left untouched.

## Recovery startup coordinator

The device adapter creates and retains `RecoveryDiagnosticsRuntime` using
paths from its verified profile. It must then call
`RegisterTwrpStartupHook()` before TWRP dispatches the one-shot callback after
fstab partition setup. The factory does not register the global callback
implicitly. The runtime and its clock must remain alive through dispatch; its
destructor unregisters a callback that has not yet been dispatched.

The callback initializes the store, imports any verified ROM spool records, then snapshots pstore. ROM import runs first so pstore capture cannot consume the shared archive budget before previous-boot ROM failures are imported. Diagnostics failure
never blocks recovery. A callback failure is not retried during the same boot.
The runtime itself does not mount partitions or select a device-specific
destination.

When the adapter does not provide a boot-session ID, the runtime attempts
to read the Linux per-boot UUID from `/proc/sys/kernel/random/boot_id`. If
neither source provides a valid ID, session startup fails closed.

The recovery runtime currently records recovery boot sessions and snapshots
pstore. An initial Android ROM producer executable and an init-service template now
exist. The executable is built against a small ROM-only diagnostics library,
not the recovery platform library. It provides bounded main/system/crash logcat snapshots, tombstone capture, pstore
snapshots and trusted install-ID input. Capture payloads are sensitive and
remain private; raw log payload export is not enabled. CSPRNG generation now
falls back to `/dev/urandom` below Android API 28. The init
template is deliberately not installed by the Soong module until ROM-specific
SELinux and trusted installer integration are qualified. It still requires ROM-specific SELinux policy, installer
provisioning of the install ID, Soong/API-level builds, runtime qualification
and stronger capture/deduplication tests before it can be enabled in a release. Automatic import is implemented behind the optional verified
adapter capability, but has not yet been runtime-qualified on Android. These are mandatory Point 3 gates,
not enabled capabilities. Production registration by a verified device
adapter and on-device startup/pstore validation also remain pending.


## ROM-side import primitive

`PosixRomDiagnosticImporter` scans only a caller-supplied, already-mounted
private directory. It serializes with the ROM spool writer through the spool's
inter-process lock, validates regular-file ownership, mode, link count, encoded
size, filename identity and AZDR checksum, and enforces a bounded source scan
(2 MiB and 4,096 records). It passes complete decoded records to an
`IRomDiagnosticImportSink`. The sink must durably commit idempotently by
`record_id`; the importer removes the source file only after acknowledgement
and syncs the source directory. If a crash occurs after sink commit but before
source removal, the sink's idempotency contract makes retry safe.

The durable archive sink commits the complete AZDR envelope and payload
under the recovery archive's `boot-diagnostics.lock`, reserves room through
the shared 2 MiB recovery retention manager, and reconciles interrupted
publication. The importer and sink are wired into the generic recovery startup hook when a
verified adapter supplies the mounted ROM spool location and expected Android
owner UID. The recovery archive initializes before import; source records are
removed only after durable idempotent sink acknowledgement.
The ROM source spool has a separate 2 MiB oldest-first bound. Recovery startup
runs a global cross-pool reconciliation pass after import and pstore capture.
Strict global oldest-first behavior during normal Android writes remains
unavailable because the ROM service cannot currently inspect and coordinate
with the recovery archive. Import is opt-in through an explicit verified
adapter capability.

## Android ROM-side integration

ROM maintainers and contributors should read [ROM-side diagnostics agent integration](ROM_SIDE_INTEGRATION.md) for the planned agent architecture, record envelope, illustrative init-service example, SELinux requirements, recovery-import contract, privacy rules and implementation checklist. That guide is explicitly a specification, not a shipped agent; its snippets are not production-ready.

## Important limitations

- Failed-boot capture depends on the kernel/bootloader configuring pstore/
  ramoops (or ERST) and persisting the previous boot. Logs never persisted
  cannot be reconstructed.
- The collector does not clear pstore; clearing kernel records is a separate,
  device-specific policy and is intentionally not performed here.
- Kernel logs may contain sensitive information. Keep the archive private and
  require explicit authorization for export.
- Device-specific pstore availability, partition durability, startup ordering,
  retention policy and hardware behavior remain unvalidated until tested on
  the target recovery device.

## Tests

Host and Android test targets cover recorder validation, persistent-store
integrity and bounded-capacity preservation, torn-tail recovery, pstore file selection and bounded
capture, filtering, export redaction/limits, query-service behavior, viewer
presentation, startup coordination and cross-class retention.


Recovery startup now invokes the global retention pass after ROM import and
pstore capture when a ROM spool directory is configured. The pass acquires the
ROM spool lock first and the recovery archive lock second, scans both pools,
and evicts the globally oldest complete record(s) until their combined
committed record bytes are at most 4 MiB. Event-journal frames are compacted
atomically; AZDR and pstore files are removed only after inode/ownership
checks. The archive must be owned by the recovery process and the ROM spool
must be owned by the explicitly configured ROM service UID. A stale ROM spool
temporary causes the pass to fail closed; the spool must reconcile its
temporary records before this pass. Both directories must be private and
distinct. Startup reports whether the global pass was attempted and succeeded.
This integration is host-tested but remains not Android-runtime-qualified.
