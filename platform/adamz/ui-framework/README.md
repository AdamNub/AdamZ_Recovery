# UI Framework and Dashboard 0.1

This device-independent UI model provides capability-filtered navigation and a dashboard
presenter and configurable three-to-five-item floating-dock model. Dock entries are capability-filtered. Dashboard actions are requests only: an injected dispatcher must route them through
the Core operation coordinator, fresh device-readiness checks, policy, preflight, and scoped
authorization. Mutating and critical actions require explicit confirmation at the presentation
boundary; Core remains authoritative and must independently authorize every action.

This is not yet an Android View/Compose renderer or finished Liquid Glass interface. Floating
dock rendering, animations, touch/keyboard focus, accessibility semantics, localization,
responsive layouts, workflow screens, and Recovery Bridge integration remain pending.
