# Design Principles

## Experience

- Original Adamz identity, not an AERA or stock TWRP visual reskin.
- Liquid Glass visual language with electric-blue accent.
- Balanced information density and premium dashboard.
- Floating dock navigation.
- Simple default flows with advanced controls available when needed.
- Accessibility, legibility, and predictable interaction take priority over decorative effects.

## Platform

- Universal architecture with device-specific adapters.
- Offline-first essential recovery.
- Optional features are modular and failure-isolated.
- Explicit interfaces between UI, services, security, recovery engine, and hardware.
- Preserve a clear boundary between TWRP-derived code and original Adamz code.

## Security and trust

- Validate before destructive actions.
- Verify packages, updates, and backup integrity.
- Require explicit authorization for privileged and remote actions.
- Do not expose secrets in logs.
- Fail safely when device or partition information is ambiguous.

## Product scope

- No AI features, models, or AI services.
- Cloud integrations are optional and user-controlled.
- Plugin marketplace is optional; core recovery works without plugins.
- Full Android builds happen on a connected PC or build server.
- Advanced Developer Studio tools must not compromise the core recovery environment.

## Engineering discipline

- Document assumptions and unresolved decisions.
- Test each subsystem independently.
- Validate device-specific behavior on real hardware before declaring compatibility.
- Never equate a successful build with a successful boot or safe operation.
