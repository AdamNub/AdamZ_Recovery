# Component Boundaries

## Ownership

| Component | Owns | Must not own |
|---|---|---|
| Adamz UI | Rendering, navigation, user input | Direct raw partition writes |
| Platform Framework | APIs, events, lifecycle, coordination | Device-specific hard-coded assumptions |
| Recovery Engine | Recovery-critical execution | UI presentation or cloud credentials |
| Device Adaptation | Hardware and partition-specific behavior | Unvalidated destructive policy |
| Security Framework | Authorization, verification, trust, audit | User-interface rendering |
| Optional Services | Cloud, remote, plugins, updates, developer features | Unrestricted engine or hardware access |
| Build and Integration | Build, packaging, validation, tests | Runtime policy bypasses |

## Operation contract

Every privileged operation should have:
- A typed request and explicit target.
- Preconditions and capability checks.
- Authorization and safety validation.
- Progress, cancellation behavior where safe, and a terminal result.
- Structured logs suitable for diagnosis.
- Defined recovery behavior after partial failure.

## Plugin boundary

Plugins are optional extensions. They must declare identity, version, requested permissions, and compatibility. The platform validates and controls access. A plugin must not receive unrestricted root-equivalent access merely because it is installed.

The precise sandbox and permission-enforcement mechanism is an implementation decision and must be validated before plugins are enabled in production builds.

## Upstream boundary

TWRP-derived recovery code and original Adamz modules should remain distinguishable through source organization, patch records, and documented interfaces. Do not silently mix upstream changes with product-specific behavior.
