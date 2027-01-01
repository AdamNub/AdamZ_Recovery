# Customization and Theme Engine 0.1

This device-independent module defines validated theme profiles and runtime theme selection.
It includes Adamz Midnight and Adamz Daylight presets, opaque ARGB design tokens, bounded
typography/spacing/radius/motion metrics, WCAG contrast checks, high-contrast thresholds,
and a reduced-motion invariant.

An injected atomic profile-store interface supports validated save/restore. `PosixThemeProfileStore` now provides bounded, versioned, mode-0600 storage with no-follow reads, current-effective-user ownership, single-link regular-file validation, temporary-file writes, fsync and atomic rename. Theme display names reject control characters. The recovery product must still choose a persistent settings path and handle unavailable/encrypted storage safely. Android resource rendering, per-control
Liquid Glass effects, live preview, and import/export are not implemented. Invalid profiles
never replace the active theme.
