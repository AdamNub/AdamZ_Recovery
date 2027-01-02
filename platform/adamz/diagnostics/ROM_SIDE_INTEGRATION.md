# Android ROM-Side Diagnostics Agent Integration

**Status: recovery-side import primitives and an initial Android ROM producer are implemented; the producer is not yet shippable.**
The shared AZDR codec, bounded POSIX spool, platform-neutral boot lifecycle
engine, recovery importer, durable archive sink, bounded archive reader and
opt-in recovery-startup invocation behind a verified device-adapter capability
exist. An initial Android executable and init service now exist. It collects bounded
system/crash logcat snapshots, tombstone files and supported pstore files.
An installer-side UUIDv4 provisioning primitive and host tests now exist, but
it is not wired into the installer because the production install workflow is
not implemented. Pure capture normalization and service-failure extraction
are shared with the Android daemon and have host/Soong tests. ROM-specific
SELinux policy, Android builds, source-access qualification and on-device
validation remain outstanding.
Do not copy the examples into a production ROM and assume capture works. This
document is the public integration contract for ROM maintainers and contributors.

## Goal

A recovery process cannot reliably collect live Android logs after a ROM has
already failed to boot. A companion agent must therefore run inside the
installed ROM, persist boot/session evidence to a private durable location,
and leave it available for Adamz Recovery to import on the next recovery boot.

The agent is a diagnostics producer only. It must never mount or format
partitions, modify boot/system/vendor images, change boot slots, clear pstore,
or perform recovery/restore operations.

## Data flow

```text
Android init
    |
    v
ROM diagnostics agent
    |-- boot/session metadata
    |-- bounded logcat and crash/tombstone snapshots
    |-- init/service failure observations
    |-- kernel/pstore references when readable
    v
Private persistent diagnostics spool
    |
    | next boot enters Adamz Recovery
    v
Recovery-side importer + archive sink
    |-- validate envelope, ownership, size and checksums
    |-- durable idempotent archive commit
    |-- automatic startup invocation via verified adapter capability
    v
4 MiB recovery diagnostics archive
    |
    v
Search / inspect / redacted export
```

## Required record envelope

Every record must be independently parseable and carry:

| Field | Requirement |
|---|---|
| schema_version | Explicit supported format version |
| record_id | Unique immutable record identifier |
| record_type | boot_start, boot_complete, boot_failure, log_snapshot, tombstone, service_failure, pstore_reference, or agent_status |
| timestamp | UTC wall-clock timestamp plus monotonic elapsed time when available |
| rom_install_id | Stable opaque identifier for this installed ROM instance; never a device serial |
| rom_fingerprint | Build fingerprint or a privacy-reviewed equivalent |
| boot_session_id | Unique ID for this Android boot attempt |
| sequence | Monotonically increasing within a session where possible |
| source | Bounded source identifier, such as init, logcat, tombstone or pstore |
| payload_length | Exact byte length, bounded before allocation |
| checksum | Integrity check for accidental corruption; not an authenticity claim |

The agent must write records atomically: write a private temporary file,
fsync it, rename without replacing an existing record, and fsync the parent
directory. A torn or invalid record is never imported as complete evidence.
Use a vetted authenticated mechanism if authenticity is later required; do
not describe an ordinary checksum as authentication.

## Shared record codec (AZDR v1)

The shared C++ codec is provided by
`adamz/diagnostics/rom_diagnostic_record.h` and
`diagnostics/src/rom_diagnostic_record.cpp`. Both the ROM producer and
recovery importer must use this codec rather than independently inventing
serializers. The format is a length-delimited binary envelope:

- Four-byte magic: `AZDR`.
- Little-endian schema version and record-type identifiers (currently v1 and
  the eight record types listed above).
- Little-endian wall-clock milliseconds, monotonic elapsed milliseconds and
  per-session sequence number.
- Five length-prefixed UTF-8 metadata strings: record ID, ROM install ID,
  build fingerprint, boot-session ID and source.
- A little-endian payload length, followed by the opaque payload bytes.
- A trailing little-endian CRC-32 over all preceding bytes.

The codec caps payloads at 256 KiB and encoded records at 264 KiB, rejects
unknown versions/types, unsafe identifiers, invalid lengths and checksum
mismatches, and clears output on decode failure. A zero wall-clock timestamp
means wall time was unavailable; monotonic time and boot-session identity
should still be supplied when available. CRC-32 detects accidental corruption
only; it does not authenticate the producer or prove installation identity.

The codec is a shared format primitive, not the Android executable or a
complete import pipeline. It does not grant access to Android log sources,
establish trusted install identity, or enable diagnostics capture. The
platform-neutral `RomDiagnosticsAgent` lifecycle engine now builds records
for boot-start, boot-complete, boot-failure and caller-supplied allowlisted
capture payloads. Android-specific source collection, boot event wiring,
trusted identity and service policy remain outside that engine.

## Durable POSIX spool writer

The recovery/host-side library now includes
`adamz/diagnostics/posix_rom_diagnostic_spool.h` and
`diagnostics/src/posix_rom_diagnostic_spool.cpp`. It writes one immutable
AZDR record per file beneath a caller-supplied, already-mounted private
directory. The implementation uses descriptor-relative operations,
`O_NOFOLLOW`, owner/mode/link-count checks, an inter-process lock,
private temporary files, file sync, no-replace hard-link publication and
parent-directory sync. Repeating an identical record ID is idempotent;
reusing an ID with different bytes fails. Abandoned private temporary files
are cleaned during initialization, and reads validate every record before
returning any results.

This is a spool primitive, not the Android service. The directory must be
created and labeled by the ROM integration; the class never mounts storage,
chooses a device path, grants log access, or starts itself at boot. The
platform-neutral lifecycle engine, initial Android executable, init template,
source capture and importer primitives now exist. Trusted install-ID provisioning now has a tested installer-side primitive:
UUIDv4 generation from the kernel CSPRNG, private 0600 publication, no-overwrite
initial creation, and compare-before-rotate semantics requiring the exact prior
ID. It accepts only a caller-supplied trusted mounted directory with verified
ownership and never creates an identity itself in the ROM daemon. The production
installer handoff remains unimplemented. Capture payload normalization and the
current service-failure classifier are now shared host-testable helpers. Host
and Soong tests have been added but have not yet been executed. ROM-specific
SELinux policy, production service qualification, on-device source access and
recovery-time global cross-pool reconciliation exists, while strict cross-pool oldest-first eviction during normal Android writes remains outstanding.

## ROM spool retention and interrupted-publication recovery

The POSIX ROM spool is independently bounded to at most 2 MiB (configurable
downward for tests; never configurable above 2 MiB) and 4,096 retained records.
After a new complete record is durably published, the spool evicts the oldest
fully decoded records until both limits are satisfied. Ordering uses wall-clock
timestamp, then monotonic elapsed time, sequence and record ID as deterministic
tie-breakers. Records are removed as whole files; the spool never truncates a
record. A single record larger than the configured budget is rejected before
publication.

Initialization repeats reconciliation after a crash. It removes validated
incomplete temporary files, but first attempts to decode and publish a complete,
checksummed temporary record left by a crash before publication. If power is lost
after the atomic no-replace link publishes a complete record but before the
temporary link is removed, recovery accepts the two links only when they identify
the same owned inode and removes the temporary name, preserving the final record. Unknown, malformed,
symlinked, multiply-linked or otherwise inconsistent entries fail closed.
The spool budget is a staging bound. It is currently separate from the
recovery event journal and pstore allocations; no single system-wide 4 MiB
accounting or oldest-first eviction across all record types is implemented
yet. The importer must coordinate transfer and source cleanup so imported
records are not retained twice indefinitely.

## ROM init integration example (illustrative)

The following is an integration template, not a ready-to-enable service declaration.
The checked-in service template is under diagnostics/android but is not
automatically installed by the Soong module. It specifies the explicit
`u:r:adamz_rom_diagnostics:s0` domain; without the ROM's matching policy
definition, init must not be configured to start the service. A ROM integration may include it
only after reviewing init placement, file contexts, directory ownership and
least-privilege SELinux access. The trusted installer must provision the
owner-only /data/misc/adamz-diagnostics-identity/install-id file; the service never
invents one. The install-ID file is deliberately outside the spool directory,
which is reserved for importer-recognized AZDR records and its lock.

```rc
# Initial integration template. Review labels and access rules for each ROM.
on post-fs-data
    # The ROM/device integration must create and label a private persistent
    # spool before starting the agent. Never guess a block device or mount.
    mkdir /data/misc/adamz-diagnostics 0700 system system
    start adamz-rom-diagnostics

service adamz-rom-diagnostics /system/bin/adamz-rom-diagnostics --daemon
    class late_start
    user system
    group log
    disabled
    oneshot
    # Production policy must explicitly constrain every readable source
    # and the private spool; do not grant broad root or unrestricted access.
```

This example deliberately does not prescribe a data partition path for every
device. The ROM integration must select a persistent location that survives
the failure modes it intends to diagnose. If the data partition is encrypted
and unavailable before unlock, pre-unlock capture is not possible from that
location. Report the limitation rather than silently claiming coverage.

## SELinux and privilege requirements

The production policy must be least-privilege and reviewed per Android
release/device. At minimum:

- Run under a dedicated service domain and dedicated non-login identity.
- Give write access only to the agent's private spool.
- Grant read access only to explicitly selected diagnostic sources that are
  available to that ROM build.
- Do not grant unrestricted access to all of /data, application-private data,
  credentials, keystore material, or unrelated system files.
- Avoid broad su, root, dac_override, or permissive-domain workarounds.
- Define and verify file labels, directory ownership, mode and link-count
  expectations for every spool object.
- Keep SELinux denials visible in agent status; never recommend disabling
  SELinux to make capture work.

No ready-to-apply .te or .fc allow rules are provided yet: the final domain,
executable label, property access, log sources and target Android policy
version must be determined from the actual agent implementation. Inventing
broad rules before those are known would be unsafe.

## Capture responsibilities

The eventual agent should:

1. Create a boot-session ID at every Android boot attempt and write a
   boot_start record as early as its permitted storage becomes available.
2. Record boot_complete only after the relevant boot-completion condition is
   observed. A missing completion record after a subsequent boot is evidence
   of an incomplete prior attempt, not proof of a specific cause. The
   platform-neutral lifecycle engine now detects prior sessions with a
   boot_start but no terminal event and appends a boot_failure marker on the
   next boot, explicitly recording that the cause is unknown. It excludes
   the current session so an agent restart does not misclassify the same boot.
3. Capture bounded, allowlisted logcat buffers and relevant crash/tombstone
   metadata. Do not collect unrestricted app data or secrets.
4. Observe init/service failures through supported Android interfaces for
   the target release; do not parse unstable private implementation details
   without version gates.
5. Preserve kernel/pstore evidence when available, but do not clear or
   overwrite the kernel's source records.
6. Flush complete records promptly and handle sudden power loss.
7. Expose an agent_status record describing unavailable sources, permission
   denials, storage exhaustion and capture gaps.
8. Apply the documented rolling policy: the ROM staging spool is bounded to
   2 MiB and the recovery archive is bounded to 2 MiB across events, pstore and
   imported AZDR records. Each pool evicts only oldest complete records within
   that pool; a global timestamp comparison across both filesystems remains a
   qualification item. Never truncate a record. The ROM agent remains disabled
   until its production capture and security integration pass validation.

## Recovery import contract

The recovery-side importer, durable archive sink, startup hook and bounded
AZDR archive reader are implemented as opt-in platform primitives. The trusted device adapter must
supply an already-mounted spool and its verified owner UID. This does not make
the ROM capture agent or complete end-to-end feature production-ready. The
import path must:

- Read only from a verified mounted location supplied by a trusted device
  adapter; never mount or guess paths itself.
- Treat all ROM-side files as untrusted input.
- Validate schema version, exact lengths, record type, timestamp bounds,
  safe identifiers, checksum, ownership, file type, link count and size
  before parsing or importing.
- Reject symlinks, hard-linked files, path traversal, duplicate IDs with
  conflicting contents, malformed records and oversized payloads.
- Stage and publish imported records transactionally; interrupted imports
  must be safely retryable and idempotent.
- Preserve the original boot/session and ROM/install identifiers.
- Enforce the 4 MiB total persistent budget as a 2 MiB ROM staging pool plus a
  shared 2 MiB recovery archive. Each pool evicts whole oldest records; global
  cross-filesystem oldest-first ordering remains unqualified. Never truncate.
- Redact sensitive values by default in viewer/export paths and require
  explicit user authorization for export.
- Record provenance and import status so the same spool is not imported
  repeatedly.

The importer must not trust a ROM fingerprint alone as proof of installation
identity. The `PosixRomDiagnosticsIdentityProvider` can consume a pre-provisioned install-ID file and boot UUID file supplied by a verified adapter. It enforces no-follow opens, separate install-file and boot-interface owner checks plus type/link/mode/size checks. The boot-session ID must be a canonical 36-character UUID with correctly placed hyphens and hexadecimal digits. It does not provision or authenticate the install ID. The ID must still be generated, bound to the installed ROM and stored by a trusted install workflow; the handoff and anti-substitution contract must be verified before production use.
The current ROM-record export path is deliberately metadata-only: it omits raw
payload bytes, build fingerprint and install ID. Raw payload viewing/export
remains blocked until a reviewed allowlist/redaction format and tests exist.

## Compatibility and privacy

Android versions and ROMs expose different log sources and permission models.
Each source is optional and must be capability-detected. Missing permissions,
SELinux denials, unavailable pstore, locked encrypted storage, and full
storage must be reported honestly.

Log data can contain tokens, account identifiers, message contents, paths and
other sensitive information. The agent must use an allowlist, avoid collecting
application-private content, restrict spool access, and redact exports. No
network upload is part of this design.

## Implementation checklist

- [x] Define the v1 record envelope and shared C++ encode/decode codec (host/Android test targets added; execution still pending).
- [x] Add the descriptor-relative POSIX spool writer and host/Soong test targets (execution pending).
- [x] Implement a 2 MiB bounded staging spool with whole-record eviction and crash reconciliation (tests added; execution pending).
- [x] Add a bounded recovery importer with trusted owner UID, durable
      idempotent sink, source locking, post-commit inode verification and
      opt-in recovery-startup integration (host/Android tests pending).
- [x] Add a platform-neutral ROM boot lifecycle engine with host/Soong test
      target (tests not yet executed).
- [x] Implement bounded, lock-coordinated search/retrieval of imported AZDR records by install, session, fingerprint, source, type, time and text.
- [x] Implement durable archive sink and shared 2 MiB recovery retention
      manager; separate 2 MiB ROM spool keeps combined persistent data bounded
      to 4 MiB. Recovery import and pstore writes reserve space across both
      pools; strict Android-side append-time global ordering remains deferred.
- [x] Implement Android boot identity/fingerprint adapter and a ROM-only
      executable target with bounded logcat, tombstone, init/service and pstore capture.
- [x] Add an init-service template; it is deliberately not installed by the
      Soong module until the ROM-specific security gate is approved.
- [x] Add a narrowly scoped SELinux domain and executable/spool/identity
      context template; keep it opt-in and deny generic proc/sysfs/tombstone
      access. Target-specific source labels and enforcing qualification remain
      required before enabling the service.
- [x] Add exact-payload deduplication for logcat, tombstone and pstore records.
- [x] Extract bounded file-capture normalization and current init/service-failure classification into shared host-testable helpers with host/Soong tests; broader failure classification remains pending.
- [x] Add trusted installer-side UUIDv4 install-ID provisioning with private atomic publication and explicit expected-old-ID rotation; wiring it into the production installer remains pending.
- [x] Implement recovery-side validation, transactional/idempotent import and
      automatic startup invocation behind a verified adapter capability.
- [x] Add focused host tests for malformed/torn/oversized records, traversal,
      symlinks, duplicate IDs, interrupted writes/imports and retention.
- [x] Add startup import-failure tests for missing capability, wrong owner,
      failed sink commit with successful retry, and corrupt source preservation.
      Execute them with the full diagnostics suite during validation.
- [ ] Expand adversarial cross-pool retention and privacy-redaction tests; all
      added diagnostics tests still require execution in the validation run.
- [x] Add Soong tests for install-ID provisioning and capture normalization; execute them and build the Android agent against supported API levels during validation.
- [ ] Validate on real ROM boots, forced boot failures, boot loops, locked-data
      scenarios, power interruption and full-storage conditions.
- [ ] Keep the feature disabled until all applicable gates pass.

## Current implementation status

The recovery-side host-testable recorder, checksummed event store, pstore
snapshot collector, recovery startup coordinator, AZDR codec, bounded ROM
spool, importer, durable archive sink, archive reader, metadata-only ROM export
and opt-in startup importer exist as host/Soong code. The 2 MiB ROM staging spool plus 2 MiB recovery archive keep the combined
persistent footprint within 4 MiB. Recovery-time reconciliation applies a
cross-pool oldest-first pass after import; normal Android writes still enforce
the ROM spool's local 2 MiB budget and cannot compare against the recovery
archive. Strict global oldest-first retention at every write remains deferred. Tests have not
yet been executed. The initial Android capture executable and init template now exist. Target-ROM SELinux source-label integration and enforcing qualification,
trusted install-ID installer handoff, raw-payload privacy-safe
viewing/export and end-to-end device tests remain unfinished. The examples above remain
integration guidance only and must not be represented as production-ready.
