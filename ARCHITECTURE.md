# Adamz Recovery — System Architecture

**Document:** System Architecture v1.0  
**Status:** Approved design baseline for Step 1  
**Scope:** Platform-level architecture; implementation and repository boundaries remain future steps.

## 1. Product definition

Adamz Recovery is a new recovery platform with an original product identity and interface, built on the TWRP recovery foundation. It is not an AERA rebrand and is not intended to be a minimal theme layered over an existing recovery.

The platform must support essential recovery operations without network access, cloud services, or third-party plugins. Device-specific behavior must be explicit and validated before privileged operations.

## 2. Architectural layers

### 2.1 Adamz UI
Owns the original Liquid Glass visual system, navigation, dashboard, operation screens, dialogs, notifications, accessibility, and responsive layouts. The UI presents operation state but does not directly perform privileged partition or block-device operations.

### 2.2 Adamz Platform Framework
Provides stable internal APIs, service discovery, device capability discovery, operation coordination, configuration, event delivery, and plugin lifecycle management. It is the boundary between presentation, services, and recovery operations.

### 2.3 Recovery Engine
Uses TWRP as the underlying recovery foundation. It is responsible for recovery-critical capabilities such as mounting, filesystem handling, package installation, backup and restore, partition operations, reboot handling, and recovery logs. Adamz-specific changes should be isolated from upstream-derived code wherever practical.

### 2.4 Device Adaptation
Provides device profiles and hardware-specific adapters for partition mapping, boot image handling, display, touch, battery, storage, and vendor-specific integration. A device name alone is never sufficient authorization to flash.

### 2.5 Security Framework
Defines authorization for privileged actions, package and update verification, plugin trust and permissions, remote authentication, backup encryption and key handling, and security audit records.

### 2.6 Optional Services
Contains capabilities that can be disabled or unavailable without disabling the recovery engine: cloud storage, remote management, plugin marketplace, update center, advanced file-manager features, and Developer Studio.

### 2.7 Build and Integration
Owns build configuration, device integration, resource packaging, feature selection, compatibility validation, and automated testing. Full Android compilation is performed on a PC or build server.

## 3. Dependency direction

The intended operation path is:

**Adamz UI → Platform APIs → Security and Operation Coordinator → Recovery Engine → Device Adapters and Hardware**

Optional services communicate through documented platform APIs. They must not gain unrestricted direct access to the recovery engine or hardware.

## 4. Logical modules

The initial logical module map is:

- `adamz-ui` — presentation and interaction.
- `adamz-core` — platform APIs, lifecycle, events, and coordination.
- `adamz-recovery` — TWRP-based recovery integration and core operations.
- `adamz-device` — device profiles and hardware adapters.
- `adamz-security` — authorization, verification, trust, and audit.
- `adamz-storage` — local storage, backup formats, and storage abstraction.
- `adamz-network` — optional network and remote-management transport.
- `adamz-plugins` — plugin runtime, permissions, and lifecycle.
- `adamz-updater` — update discovery, verification, and installation coordination.
- `adamz-developer` — diagnostic and device-development tools.

These are logical responsibilities, not a decision about repository count or build-system boundaries. Those decisions belong to Step 3.

## 5. Cross-cutting requirements

1. Recovery independence: essential recovery remains functional offline.
2. Failure isolation: optional component failure cannot crash the recovery engine.
3. Device verification: validate hardware identity, partition layout, and required capabilities before destructive actions.
4. Security boundaries: privileged actions require policy checks and validation.
5. Upstream maintainability: keep TWRP-derived changes distinguishable from original Adamz components.
6. Resource management: optional services must have bounded CPU, memory, and storage use.
7. Testability: services expose testable interfaces and documented failure behavior.

## 6. Explicit exclusions

- AI, local AI models, and cloud AI services.
- Mandatory internet connectivity or cloud accounts.
- Mandatory plugin downloads.
- Full Android compilation on the recovery device.
- Unverified automatic partition detection.
- Flashing based only on a reported device name.

## 7. Step 1 completion criteria

- [x] Component architecture documented.
- [x] Logical module responsibilities defined.
- [x] Dependency and privilege boundaries described.
- [x] Failure and fallback behavior documented.
- [x] TWRP foundation and Adamz-specific separation established as a design rule.
- [ ] Implementation-level API contracts — later engineering step.
- [ ] Repository and source-manifest boundaries — Step 3.
- [ ] Device-porting contract — Step 4.

## 8. Decisions deferred

The exact TWRP base revision, patch-maintenance mechanism, language and process boundaries, plugin sandbox implementation, cryptographic format details, update signing infrastructure, and repository layout are intentionally deferred to subsequent steps. This document does not claim those mechanisms are implemented.
