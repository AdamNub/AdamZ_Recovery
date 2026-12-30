# UI Framework and Dashboard 0.1

This device-independent UI model provides capability-filtered navigation and a dashboard
presenter and configurable three-to-five-item floating-dock model. Dock entries are capability-filtered. Dashboard actions are requests only: an injected dispatcher must route them through
the Core operation coordinator, fresh device-readiness checks, policy, preflight, and scoped
authorization. Mutating and critical actions require explicit confirmation at the presentation
boundary; Core remains authoritative and must independently authorize every action.

This is a native TWRP minui renderer, not an Android View/Compose application. The TWRP theme overlay renders the dashboard, four-item dock and appearance page across portrait/landscape HDPI/MDPI variants. Dashboard action IDs pass through the Core dispatcher, which validates action, operation type, capability and risk before navigating to native TWRP pages. GPU refraction, animations, hardware touch/keyboard focus, accessibility semantics, localization, broader resolution coverage and Core-mediated operation submission remain pending.


## TWRP renderer integration

The `GlassComponentRenderer` draws bounded rounded surfaces, layered shadows, translucent tint,
Fresnel-weighted edge highlights and specular overlays. The pinned TWRP minui adapter is connected through
`libadamz_twrp_ui` and upstream patches that register the `<glass>` GUI object, shared per-frame
framebuffer capture and Core-validated workflow navigation. Supported RGBX8888/RGB565 surfaces use a bounded downsampled software backdrop blur with radial chromatic dispersion; unsupported formats fall back to translucent glass. GPU refraction and true optical distortion are not claimed. A future GPU-capable canvas can implement the same `IGlassCanvas` contract.

Apply the UI patches only to the exact TWRP revision pinned in `manifests/adamz-nashc.xml`:
```sh
bash tools/apply-adamz-twrp-ui.sh /path/to/android-build-top
```

The dashboard routes install, backup, restore, wipe, mount, file-manager, reboot and log actions through the Core action-ID dispatcher before opening matching native TWRP pages. The appearance page exposes persisted Midnight/Daylight palettes, accent presets, high-contrast mode and reduced-motion preference. Native page submission still uses TWRP handlers; the production Core Recovery Bridge submit adapter remains pending.


## Core-driven workflow screens

`WorkflowScreenPresenter` provides a typed screen model for all twenty recovery workflow kinds: required fields, operation risk, confirmation/approval requirements, safety notes, progress states and cancellation routing. The dashboard navigation dispatcher validates action ID, operation type, capability and risk before opening the typed screen. The separate `CoreWorkflowSubmissionDispatcher` validates the same action contract for completed native forms, invokes `WorkflowSubmissionAdapter`, and routes the typed request to `RecoveryWorkflowCoordinator`; it reports accepted submissions through an injected observer. Core still performs fresh identity, preflight, policy and scoped-approval checks. Host tests cover submission dispatch, capability substitution and risk-downgrade rejection.

The XML theme includes adaptive portrait and landscape HDPI/MDPI layouts. Dashboard navigation passes through the Core action-ID/capability/risk dispatcher before opening native TWRP pages. The dispatcher and submission interfaces are implemented. `CoreWorkflowRuntime` composes the presenter, native submission adapter, Core-backed dispatcher and dashboard presenter; `TwrpWorkflowRuntimeBinding` provides a lifetime-scoped binding for the TWRP GUI submit action. Host tests exercise the composed dashboard path. The device port must still supply concrete form-input, scoped-approval and observer providers, instantiate/bind the runtime in the recovery lifecycle, and provide the production Core Recovery Bridge backend. No device operation is enabled by the host fixture.


## Persistent diagnostics viewer model

The native UI framework now includes `DiagnosticViewerPresenter`, a presentation
model for a recovery diagnostics page. It builds bounded rows with event time,
boot-session ID, severity, source, event code and summary; selection produces a
structured detail view. Refreshes use `DiagnosticLogService`, preserving the
persistent store's integrity checks and query limits. Export is rejected unless
the caller explicitly supplies the user's confirmation, and the JSON exporter
continues to enforce byte/event bounds and sensitive-value redaction.

This is the tested viewer presentation layer, not yet a finished visible TWRP
page. The device theme still needs native controls for filter/search input,
row selection, detail display, confirmation dialog and destination picker, plus
lifecycle wiring to a persistent store instance. No automatic export or sharing
is performed by the presenter.
