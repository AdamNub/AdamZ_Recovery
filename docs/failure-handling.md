# Failure Handling and Fallbacks

A failure in an optional feature must not take down essential recovery functionality. Destructive operations must never report success when completion or integrity is uncertain.

| Failure | Required response |
|---|---|
| Liquid Glass UI fails | Fall back to a basic recovery interface where feasible |
| Plugin crashes or hangs | Isolate and disable the plugin; preserve core recovery |
| Network unavailable | Continue offline; mark network features unavailable |
| Update verification or installation fails | Stop the update path safely and preserve a usable recovery route |
| Device profile is invalid or incomplete | Block affected destructive operations |
| Backup integrity verification fails | Mark backup invalid; do not offer it as verified for restore |
| Developer tool fails | Keep normal recovery operations available |
| Storage becomes unavailable | Stop affected operation safely and report partial-state details |
| Operation is interrupted | Record the last known state and provide a safe next action; never assume rollback succeeded |

## Operation states

Privileged operations should expose explicit states such as requested, validating, authorized, running, completed, failed, cancelled, and recovery-required. The exact state machine will be specified with the operation API.

## Recovery after partial failure

For each operation, engineering documentation must identify which steps are atomic, which can leave partial changes, whether rollback is possible, and what the user must do next. Rollback must never be promised where the underlying partition or filesystem operation cannot guarantee it.

## Diagnostics

Failure reports should include a stable error code, operation identifier, relevant non-secret context, and actionable guidance. Secrets and authentication material must be excluded.
