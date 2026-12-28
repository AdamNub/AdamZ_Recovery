# Customization and Theme Engine 0.1

This device-independent module defines validated theme profiles and runtime theme selection.
It includes Adamz Midnight and Adamz Daylight presets, opaque ARGB design tokens, bounded
typography/spacing/radius/motion metrics, WCAG contrast checks, high-contrast thresholds,
and a reduced-motion invariant.

The engine is currently in-memory. Durable preferences, Android resource rendering, per-control
Liquid Glass effects, live preview, and import/export are not implemented. Invalid profiles
never replace the active theme.
