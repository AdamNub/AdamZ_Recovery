# Adamz Boot Diagnostics

This module provides device-independent diagnostics primitives for recovery and
previous-boot failure investigation.

## Implemented components

- `BootDiagnosticsRecorder`: session-scoped, sequenced metadata events.
- `PosixBootDiagnosticsStore`: checksummed records, owner-only files, a
  bounded 2 MiB event journal with whole-record oldest-first retention and
  bounded recent-event retrieval. This is currently a separate allocation,
  not yet part of one aggregate 4 MiB manager.

- `PosixRomDiagnosticImporter`: validates ROM-side AZDR spool files from a
  caller-supplied trusted mount, serializes with the ROM spool lock, commits
  through a durable idempotent sink, and deletes each source only after the
  sink acknowledges success.
- `PosixRomDiagnosticArchiveSink`: preserves complete AZDR records in the
  recovery archive using owner-only files, a shared archive lock, atomic
  no-overwrite publication, idempotent record IDs and crash reconciliation
  for both pre-publication and link-before-cleanup interruption. It is not
  yet wired to startup and still needs aggregate retention-manager
  coordination.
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
  pstore collector and startup coordinator; the device adapter supplies the
  profile-selected paths and clock.
- `RecoveryDiagnosticsStartup`: coordinates persistent-store initialization,
  recovery session creation, a startup event and initial pstore capture.

## Persistent store and retrieval

The POSIX event store uses checksummed records, restrictive owner-only
permissions, and a bounded 2 MiB event journal. Pstore snapshots currently
have a separate 2 MiB class-local archive budget in the same private
directory. Both writers coordinate on the same inter-process lock, but they
do not yet perform aggregate accounting across event, pstore and imported
ROM records. Therefore the current implementation must not be described as
enforcing the mandatory system-wide 4 MiB budget. A shared retention manager
and durable ROM archive sink remain required. Within each existing store,
when an append would exceed its class-local capacity, it removes
the minimum number of oldest complete frames needed to make room, writes the
surviving complete frames and new frame to a private temporary file, syncs it,
and atomically renames it over the active log. It never truncates a committed
record or publishes a partial replacement. A crash before publication leaves
the previous active log intact; complete pstore temporary snapshots carry
their intended identity and byte count so initialization can sync and publish
them, while incomplete or legacy temporary files are removed. Timestamps, boot-session IDs, sequence numbers
and checksums are preserved for retained records. Retention is automatic and oldest-first within each existing record class.
The event journal migrates older 4 MiB installations by removing only the
oldest whole frames needed to meet its 2 MiB allocation. These separate
limits are an interim implementation and do not satisfy the global retention
requirement. The UI should disclose that oldest diagnostics may be removed as
new records arrive. The store repairs only an incomplete final frame at
EOF; a complete frame with a checksum failure always fails closed. Recent
retrieval is capped at 1,000 events. The reader revalidates owner, single-link
regular-file type and restrictive permissions before reading. The query
service reads only through this verified store path and clears output on
invalid requests or read failures.

## Filtering and search

Queries support severity, source, exact boot-session ID, inclusive timestamp
bounds, and case-insensitive ASCII substring matching across session ID, event
code and summary. Filters are conjunctive, input order is preserved, and the
result limit is bounded.

## Controlled export and viewer presentation

JSON export is bounded by event count (default 1,000) and output bytes
(default 256 KiB); it emits only complete events and escapes JSON control
characters. Sensitive key/value pairs such as passwords, tokens, secrets,
authorization credentials, cookies, private keys and API keys are redacted by
default. The viewer presenter requires explicit caller confirmation before
returning export data. It does not write files or transmit data: a future
TWRP-facing UI/runtime must still choose a trusted destination and obtain
authorization.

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

The callback initializes the store and snapshots pstore. Diagnostics failure
never blocks recovery. A callback failure is not retried during the same boot.
The runtime itself does not mount partitions or select a device-specific
destination.

When the adapter does not provide a boot-session ID, the runtime attempts
to read the Linux per-boot UUID from `/proc/sys/kernel/random/boot_id`. If
neither source provides a valid ID, session startup fails closed.

The recovery runtime currently records recovery boot sessions and snapshots
pstore. The installed-ROM side agent, ROM init/SELinux integration, logcat and
tombstone/dropbox capture, install identity handoff, and automatic import of
ROM-side records are not yet implemented. These are mandatory Point 3 gates,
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

The durable archive sink now commits the complete AZDR envelope and payload
under the recovery archive's `boot-diagnostics.lock`, with atomic
no-overwrite publication and retry reconciliation for crashes before
publication and after linking. The importer and sink are still not wired into
the recovery startup hook, and no trusted adapter supplies the mounted ROM
spool location. The 2 MiB ROM source-spool bound is separate from recovery
storage. The event journal, pstore snapshots and imported AZDR files still do
not share one aggregate 4 MiB oldest-first retention manager. That manager,
the bounded staging-to-archive handoff and end-to-end integration remain
mandatory work. The importer is not enabled by default.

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
presentation and startup coordination.
