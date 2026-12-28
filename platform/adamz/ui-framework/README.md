# UI Framework and Dashboard 0.1

This device-independent UI model provides capability-filtered navigation and a dashboard
presenter and configurable three-to-five-item floating-dock model. Dock entries are capability-filtered. Dashboard actions are requests only: an injected dispatcher must route them through
the Core operation coordinator, fresh device-readiness checks, policy, preflight, and scoped
authorization. Mutating and critical actions require explicit confirmation at the presentation
boundary; Core remains authoritative and must independently authorize every action.

This is a native TWRP minui renderer, not an Android View/Compose application. The TWRP theme overlay renders the dashboard, four-item dock, appearance page and routes to TWRP's built-in recovery workflows. GPU refraction, animations, hardware touch/keyboard focus, accessibility semantics, localization, broader resolution coverage and full Core-mediated TWRP workflow submission remain pending.


## TWRP renderer integration

The `GlassComponentRenderer` draws bounded rounded surfaces, layered shadows, translucent tint,
edge borders and specular highlights. The pinned TWRP minui adapter is connected through
`libadamz_twrp_ui` and a small upstream patch that registers the `<glass>` GUI object in the
page parser. TWRP minui exposes framebuffer fills but no backdrop sampling or shader API, so
this renderer uses a translucent glass approximation; it does not claim true backdrop blur,
refraction or chromatic dispersion. A future GPU-capable canvas can implement the same
`IGlassCanvas` contract.

Apply the UI patches only to the exact TWRP revision pinned in `manifests/adamz-nashc.xml`:
```sh
bash tools/apply-adamz-twrp-ui.sh /path/to/android-build-top
```

The dashboard routes to TWRP's existing install, backup, restore, wipe, mount, file-manager,
advanced-tools, reboot and log pages. The appearance page exposes persisted Midnight/Daylight
palettes, accent presets, high-contrast mode and reduced-motion preference. The full platform workflow coordinator
remains a separate Core boundary; TWRP page actions are not yet all mediated by that coordinator.


## Core-driven workflow screens

`WorkflowScreenPresenter` provides a typed screen model for all twenty recovery workflow kinds: required fields, operation risk, confirmation/approval requirements, safety notes, progress states and cancellation routing. The dashboard dispatcher validates action ID, operation type, capability and risk before opening the typed screen. Its `Start` method delegates to `RecoveryWorkflowCoordinator`; it performs no device I/O. Host tests exercise the screen models against a simulated backend, including mismatched screens, missing confirmation, progress and recovery-required states.

The XML theme includes adaptive portrait and landscape HDPI/MDPI layouts. Dashboard navigation passes through the Core action-ID/capability/risk dispatcher before opening native TWRP pages. Actual operation submission still uses TWRP-native handlers; a production Core Recovery Bridge adapter remains a release gate.
