# Plugin Manifest Contract v1

A manifest is parsed by a future bounded package reader and converted into the typed `PluginManifest` structure. This document specifies fields; it does not define a package container or signature algorithm.

| Field | Requirement |
|---|---|
| `plugin_id` | Stable publisher-scoped identifier; 1–96 ASCII letters, digits, dot, underscore or hyphen |
| `version` | Exactly three numeric components, no leading zeroes except zero |
| `minimum_core_api` | Same strict version format; installation is denied when Core is older |
| `publisher_id` | Stable publisher identity, 1–96 characters |
| `package_digest` | 64 hexadecimal SHA-256 characters over the exact package bytes |
| `requested_capabilities` | 1–32 unique capability identifiers from the platform allowlist |

## Initial capability identifiers

- `ui.panel` — register a constrained UI panel.
- `ui.action` — register a declared UI action.
- `device.inspect` — request sanitized read-only device inspection.
- `storage.read` — request provider-mediated read-only storage access.
- `network.connect` — request a mediated network session.
- `logs.read` — request sanitized diagnostic log access.
- `backup.create` — request backup creation through the backup service.

A capability declaration is a request, not a grant. The platform must show the exact requested set to the user and store only explicitly approved grants. Revocation must stop the plugin and remove its grants. Plugins cannot grant permissions to themselves or other plugins.

## Trust and execution requirements

1. Verify the package digest from the package bytes; do not trust a manifest-supplied digest by itself.
2. Verify a publisher signature against a pinned, revocable trust store and bind evidence to publisher ID, package digest and trust key.
3. Reject malformed, duplicate, unknown, revoked, incompatible or oversized metadata.
4. Do not load arbitrary native code into the recovery process.
5. Run plugins only through a separately qualified sandbox host with process/runtime isolation, memory/CPU limits, bounded IPC, capability checks on every host call, and crash containment.
6. Do not expose raw block paths/file descriptors, unrestricted shell, secret-store internals, credentials, Recovery Bridge internals or direct partition-write APIs.
7. Route privileged work through the existing operation coordinator, fresh device readiness checks and scoped authorization.

The current C++ runtime implements typed metadata validation, injected verifier evidence, explicit permission consent and lifecycle delegation. The actual package parser, signed container, trust-store adapter and sandbox host are not implemented. Until those exist, third-party executable plugins must remain disabled.
