# Customization and UI Framework — implementation 0.1

## Customization and theme engine
The customization module provides Adamz Midnight and Adamz Daylight presets, opaque ARGB
tokens, bounded spacing/typography/radius/motion metrics, WCAG contrast checks (4.5:1 normal
text, 7:1 high-contrast text, 3:1 accent/background), and reduced-motion validation requiring
zero motion scale. An injected atomic profile-store contract supports validated save/restore. `PosixThemeProfileStore` provides versioned, bounded, mode-0600 storage with no-follow reads and atomic replacement. The pinned TWRP appearance page separately persists its active palette tokens, high-contrast mode and reduced-motion preference through TWRP DataManager variables; the POSIX store is not yet wired to a product-selected settings path. Invalid profiles never replace the active theme.

Theme import/export, live preview and per-component GPU blur/refraction are not included yet. The pinned TWRP minui renderer supports rounded translucent surfaces, shared per-frame downsampled software backdrop blur, radial chromatic dispersion, Fresnel-weighted edge lighting, layered shadows, borders and specular highlights. GPU refraction and true optical distortion remain pending.

## UI framework and dashboard
The UI model provides a configurable three-to-five-item floating-dock model, validated navigation IDs, a bounded destination count, capability-filtered
visibility, selected-destination state, dashboard tiles based on capability availability, and
action dispatch through an injected Core-facing interface. Mutating and critical actions require
explicit presentation confirmation.

`WorkflowScreenPresenter.Start` delegates to `RecoveryWorkflowCoordinator`, which performs the workflow preflight and backend handoff. The dashboard dispatcher validates action identity, operation type, capability and risk before opening the matching typed screen. The TWRP dashboard now routes navigation through the Core action dispatcher, but its native page submit handlers are not yet wired to that submission path. A UI confirmation flag is
not security evidence.

## Validation boundary
Host tests cover deterministic theme, navigation and dashboard behavior. They do not validate
Android rendering, hardware accessibility, touch input, animations, real recovery operations or
device compatibility.


## Pinned TWRP UI adapter

The TWRP integration adds a native `<glass>` GUI object backed by the Adamz glass-surface renderer.
The renderer captures one shared framebuffer snapshot per page frame and applies a bounded downsampled software backdrop blur, radial chromatic dispersion and Fresnel-weighted edge lighting, followed by rounded tint, border, shadow and specular overlays. Unsupported framebuffer formats use a translucent fallback. The pinned minui API has no GPU shader/refraction pipeline; true refractive optics are not claimed. The custom dashboard routes into TWRP's existing recovery pages.
The appearance page persists palette, high-contrast and reduced-motion preferences in TWRP DataManager.


## Core-driven workflow screen prototypes

The UI framework includes `WorkflowScreenPresenter` for all twenty workflow kinds. It defines field requirements, risk labels, explicit confirmation/scoped-approval requirements, safety notes, progress projection and cancellation routing. The dashboard dispatcher validates action ID, operation type, capability and risk before opening a typed screen. Submission delegates only to `RecoveryWorkflowCoordinator`; the presenter has no direct device I/O. Host tests use a simulated backend. The TWRP XML overlay includes adaptive portrait and landscape HDPI/MDPI layouts. Dashboard action IDs pass through the Core dispatcher, which validates action identity, operation type, capability and risk before navigating to native TWRP pages. Native page submit handlers are not yet wired to `WorkflowScreenPresenter.Start` or `RecoveryWorkflowCoordinator`.
