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

## nashc status

The current nashc profile remains a source-audit draft and is not certified.
No production diagnostics destination or pstore capability is enabled for it
until runtime partition evidence, mount safety, and on-device persistence tests
are completed.
