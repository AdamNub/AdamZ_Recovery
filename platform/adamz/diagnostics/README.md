# Adamz Boot Diagnostics

This module provides device-independent diagnostics primitives for recovery and
previous-boot failure investigation.

## Implemented components

- `BootDiagnosticsRecorder`: session-scoped, sequenced metadata events.
- `PosixBootDiagnosticsStore`: checksummed append-only records, owner-only
  files, a 4 MiB active log and one rotated generation, plus bounded recent-event
  retrieval for the diagnostics viewer.
- `PosixPstoreCollector`: copies known Linux pstore/ramoops record files into
  an already-mounted private archive directory.

## Event retrieval

`PosixBootDiagnosticsStore::ReadRecent` reads the rotated generation followed
by the active generation, verifies frame checksums and payload bounds, and
returns at most 1000 newest records. A failed read clears the output. The API
returns structured events; UI filtering, search presentation, and explicit
redacted export are separate layers and are not yet complete.

## Event filtering and search

`FilterDiagnosticEvents` applies conjunctive filters to a bounded set returned
by `ReadRecent`: severity, source, exact boot-session ID, inclusive timestamp
bounds, and case-insensitive ASCII substring search across session ID, event
code, and summary. Input order is preserved and an optional result limit bounds
the returned copy. The query layer does not read files itself or bypass the
store's integrity and size checks.

## Controlled log export

`ExportDiagnosticEventsJson` serializes structured events as a valid JSON array.
Export is bounded by both event count (default 1,000) and output bytes (default
256 KiB); it never emits a partial JSON event. String fields are JSON-escaped,
including control characters. Sensitive key/value pairs such as password,
token, secret, authorization, cookie, private-key, and API-key fields are
redacted by default. Disabling redaction is an explicit caller decision and
should only be exposed behind a user-confirmed export flow. The export helper
does not write files or transmit data; the UI/runtime must obtain explicit
authorization and choose a trusted destination.

## Viewer-facing query service

`DiagnosticLogService` is the UI-neutral facade for the diagnostics viewer.
It reads only through `PosixBootDiagnosticsStore::ReadRecent`, caps each read
at 1,000 events, applies the existing conjunctive query filters, and can pass
the selected events to the bounded JSON exporter. Failed reads clear results;
invalid zero-sized reads fail closed. The service does not mount storage,
change logs, write export files, or transmit data.

The presentation layer still owns the visible viewer, selection state, explicit
confirmation, destination selection and share/upload policy. This service is
the tested data path for those future UI controls, not a claim that the TWRP
viewer or device startup integration is already wired.

## Pstore capture contract

The caller supplies both directories. A typical Android/Linux pstore source is
`/sys/fs/pstore`; the destination must be a trusted directory on a persistent
filesystem that recovery has already mounted and verified. This module does
not mount partitions, select a partition, or create a persistent filesystem.

The collector:

- Recognizes `console-ramoops*`, `dmesg-ramoops*`,
  `pmsg-ramoops*`, `ftrace-ramoops*`, and `dmesg-erst*` records.
- Opens source entries without following symlinks and accepts regular files only.
- Copies at most 16 records, 512 KiB per record, and 2 MiB per capture;
  the returned report counts records truncated by either byte limit.
- Writes owner-only snapshots using a temporary file, fsync and no-overwrite
  publication.
- Leaves every source pstore record untouched.

A repeated capture using the same timestamp will not overwrite existing
snapshots; those entries are reported as skipped. The caller should provide a
stable capture timestamp and persist the returned report as a diagnostic event.

## Recovery startup coordinator

`RecoveryDiagnosticsStartup` coordinates store initialization, boot-session
creation, an initial recovery-startup event, and the first pstore snapshot.
The device runtime must call it after the diagnostics destination is mounted
and verified, but before pstore is cleared or rotated. It intentionally does
not block recovery startup when diagnostics storage is unavailable.

The coordinator is implemented and host-testable; automatic invocation from
the actual TWRP/nashc startup path is still pending device-runtime wiring.

## Important limitations

- The startup coordinator is implemented and host-testable, but the actual
  TWRP/nashc runtime must still invoke it after the persistent diagnostics
  destination is mounted and before any platform component clears or rotates pstore.
- Capturing failed-boot logs depends on the device kernel/bootloader having
  configured pstore/ramoops (or ERST) and actually persisted the previous boot.
  Logs that were never persisted cannot be reconstructed by recovery.
- The collector does not clear pstore. Clearing kernel records is a separate,
  device-specific policy and is intentionally not performed here.
- The contents of kernel logs may contain sensitive information. The
  destination must remain private; export must be an explicit user-authorized
  operation with appropriate redaction.
- Device-specific pstore availability, partition durability, startup ordering,
  retention policy, and hardware behavior remain unvalidated until tested on
  the target recovery device.

## Tests

Host and Android test targets cover pstore file selection, symlink rejection,
copy preservation, duplicate snapshot protection, and bounded/private output.
