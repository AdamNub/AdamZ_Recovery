# Recovery Diagnostics Device Adapter Contract

## Purpose

The universal diagnostics runtime does not know device partition names, mount
points, filesystem layouts, or pstore locations. A device adapter implements
`IRecoveryDiagnosticsDeviceAdapter` and supplies a configuration only after
the device profile has been trusted and the required storage has been checked.

## Required behavior

- Confirm profile schema and trust state using the device framework.
- Confirm that the profile matches the running device; aliases alone are not
  authorization.
- Confirm the persistent destination is already mounted, writable, private,
  and safe for bounded diagnostics files.
- Return no configuration when any required check is unknown or fails.
- Report pstore as optional. Do not invent a pstore path or clear source records.
- Never mount a partition, select a fallback partition, or perform device
  discovery from the universal diagnostics runtime.
- Keep device paths and hardware-specific checks inside the device adapter.

The factory rejects unverified profiles, unmounted destinations, relative
paths, and dot-segment paths. The POSIX store independently checks the final
directory and file types and permissions. These checks complement rather than
replace the adapter's mount-identity and profile-trust checks.

## Startup integration order

The factory creates a runtime; it deliberately does not register a global TWRP
callback as a side effect. The device integration owner must:

1. Verify the active device profile and persistent destination.
2. Create and retain the runtime with
   `CreateRecoveryDiagnosticsRuntime(adapter, clock, boot_session_id)`. Supply
   a unique session ID when available; an empty value falls back to the Linux
   per-boot UUID. This identifies the recovery kernel boot only; the ROM-side
   agent must record its own boot session and link it to the installed ROM.
3. Call `runtime->RegisterTwrpStartupHook()` and check that it succeeds.
4. Keep the runtime and clock alive through TWRP startup.
5. Allow the TWRP startup patch to dispatch the callback after fstab partition
   setup. The callback initializes diagnostics but must never block recovery
   startup if diagnostics storage is unavailable.
6. Unregister before destroying the runtime; the runtime destructor also
   unregisters a still-pending callback.

Registration must happen before TWRP calls
`adamz_diagnostics_notify_recovery_startup()`. The lifecycle bridge is
one-shot: after dispatch, a failed callback is not retried during that boot.
A failed registration must be treated as diagnostics unavailable, not as
permission to guess another path or mount a partition.

## nashc status

The current nashc profile remains a source-audit draft and is not certified.
No production diagnostics destination or pstore capability is enabled for it
until runtime partition evidence, mount safety, and on-device persistence tests
are completed.
