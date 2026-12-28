# System Overview

Adamz Recovery is organized as seven cooperating architectural layers:

1. **Adamz UI** — original Liquid Glass interface and user interaction.
2. **Platform Framework** — stable APIs, service lifecycle, events, and operation coordination.
3. **Recovery Engine** — TWRP-based recovery-critical operations.
4. **Device Adaptation** — validated device profiles and hardware-specific integration.
5. **Security Framework** — authorization, verification, trust, and audit.
6. **Optional Services** — cloud, remote management, plugins, updates, and developer tools.
7. **Build and Integration** — build configuration, packaging, device integration, and testing.

## Runtime flow

A user action begins in the UI. The UI submits a request through a platform API. The operation coordinator checks the request and asks the security framework to authorize it. The recovery engine executes an approved operation through the appropriate device adapter. Progress and results return through platform events to the UI.

The UI is not a privileged execution environment. Optional services use platform APIs and cannot bypass the security and operation-coordination path.

## Offline behavior

Local installation, supported backup and restore, partition inspection, and other core recovery functions must not depend on cloud access. Network-backed features are enhancements only.

## Product identity

The interface is original Adamz design: Liquid Glass visual language, electric-blue accent, balanced information density, premium dashboard, and floating dock navigation. The visual layer must not compromise legibility, accessibility, or reliable operation under constrained recovery hardware.
