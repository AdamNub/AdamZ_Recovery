# Customization and Theme Engine 0.1

This device-independent module defines validated theme profiles and runtime theme selection.
It includes Adamz Midnight and Adamz Daylight presets, opaque ARGB design tokens, bounded
typography/spacing/radius/motion metrics, WCAG contrast checks, high-contrast thresholds,
and a reduced-motion invariant.

An injected atomic profile-store interface supports validated save/restore without coupling the engine to a storage backend. The engine itself remains in-memory when no store is supplied; no durable Android preference backend exists yet. Android resource rendering, per-control
Liquid Glass effects, live preview, and import/export are not implemented. Invalid profiles
never replace the active theme.
