# Adamz Recovery — Master Source Architecture

Status: architecture baseline v1.0 (design complete; implementation pending)

## 1. Purpose

This document is the authoritative platform-level source architecture for Adamz Recovery. It defines the source boundaries, module ownership, dependency direction, security boundaries, interfaces, repository layout, and implementation order before device-specific porting begins.

Adamz Recovery is an original recovery platform built on the Team Win Recovery Project (TWRP) foundation. TWRP remains the proven recovery engine and device-facing recovery framework; Adamz supplies its own platform services, user experience, workflow orchestration, security policy, extensibility model, and developer tooling.

This is an architecture specification. It does not claim that the modules, APIs, repositories, or device-independent product have already been implemented.

## 2. Non-negotiable product constraints

- No AI features, local models, hosted AI services, or AI dependencies.
- Offline-first: essential recovery operations work without internet, cloud accounts, marketplace access, or plugins.
- Local-first: user data and operation metadata remain on-device unless the user explicitly exports or synchronizes them.
- Explicit consent for destructive operations, remote actions, cloud access, and update installation.
- Device capability is never inferred solely from a marketing name or a guessed partition map.
- UI code never receives unrestricted raw block-device access.
- Plugins never receive unrestricted recovery-engine or raw-device access.
- Every destructive operation has preflight checks, a confirmation boundary, progress reporting, and a defined failure state.
- Optional features must fail closed without disabling core recovery.
- Build provenance, source revisions, licenses, and third-party notices are recorded for every release.

## 3. Platform layers

### L0 — Hardware and boot environment
Bootloader, kernel, device tree, recovery ramdisk, block devices, input/display, USB, storage controllers, and trusted execution environment. Device-specific and outside the universal platform.

### L1 — TWRP recovery foundation
Pinned upstream recovery source and required upstream libraries. Owns mature low-level recovery primitives such as partition handling, mounting, package installation, backup/restore mechanisms, recovery lifecycle, and recovery-specific utilities. Adamz should minimize modifications to upstream files and maintain a separately reviewable integration patch layer.

### L2 — Adamz device adaptation
Device profile, partition map evidence, capability declarations, boot/slot adapter, storage adapter, display/input adapter, USB/ADB adapter, encryption adapter, and hardware quirks. This layer is device-specific and must be validated on hardware.

### L3 — Adamz recovery integration
The only trusted bridge between Adamz platform services and TWRP/device operations. Provides capability checks, operation scheduling, preflight, authorization hooks, progress, cancellation where safe, error normalization, audit events, and recovery lifecycle coordination.

### L4 — Adamz Core
Owns platform lifecycle, module registry, operation coordinator, event bus, configuration, localization, diagnostics, capability registry, and stable internal service contracts. Core is independent of the visual design.

### L5 — Adamz Security
Policy engine, permission checks, confirmation tokens, integrity verification, secure settings, secret handling, backup encryption orchestration, plugin sandbox policy, and security audit records. Security decisions are enforced in trusted services, not only in UI.

### L6 — Adamz Services
Storage catalog, file operations, archive handling, network transports, cloud providers, PC Bridge, updater, backup catalog, and notification/status services. Optional services depend on stable Core and Security APIs.

### L7 — Adamz UI
Original Liquid Glass interface, design system, navigation dock, dashboard, workflow screens, accessibility, themes, animations, and UI state. UI calls service contracts and never talks directly to TWRP internals or block devices.

### L8 — Extension and developer environment
Plugin SDK, permission manifests, plugin manager, developer console, diagnostics, device profile editor, boot-image utilities, kernel utilities, and external build orchestration. Extensions are capability-limited. Full Android compilation runs on a PC or build server, not inside recovery.

## 4. Canonical source tree

The canonical local workspace is:

```text
AdamzRecovery/
  .repo/
  bootable/recovery/                 # pinned TWRP foundation
  vendor/twrp/                       # pinned TWRP build integration
  platform/adamz/core/
  platform/adamz/recovery-bridge/
  platform/adamz/security/
  platform/adamz/storage/
  platform/adamz/network/
  platform/adamz/update/
  platform/adamz/backup/
  platform/adamz/remote/
  platform/adamz/plugin-runtime/
  ui/adamz/
  sdk/plugin-api/
  developer/studio/
  device/adamz/common/
  device/adamz/<codename>/           # only after device-port phase begins
  vendor/adamz/common/
  vendor/adamz/<codename>/
  kernel/<vendor>/<codename>/        # selected per device and kernel strategy
  tools/adamz/
  tests/architecture/
  tests/core/
  tests/security/
  tests/integration/
  docs/
  licenses/
  manifests/
```

This is a target layout, not a claim that these directories or source projects already exist. The manifest maps independently maintained repositories into these checkout paths.

## 5. Trust boundaries

- UI → Core: typed requests and presentation-safe results only.
- Core → Recovery Bridge: validated operation requests with explicit capability requirements.
- Recovery Bridge → TWRP/device adapter: privileged, audited operations.
- Core → Security: policy decisions and authorization lifecycle.
- Optional services → Core/Security: narrow APIs; no bypass to the recovery engine.
- Plugins → Plugin API broker: declared capabilities only.
- Remote clients → Remote service: authenticated, scoped, expiring sessions; destructive actions require local approval by default.
- Update service → Security: signature and integrity verification before installation.
- Developer tools → device adapters: read-only by default; writes require explicit developer mode, capability checks, and confirmation.

## 6. Cross-cutting contracts

Every operation request carries:
- unique operation ID;
- operation type and target resource;
- requested capabilities;
- caller identity (core module, UI workflow, or plugin);
- user-approval state and authorization reference;
- preflight result;
- progress state;
- cancellation policy;
- structured result/error;
- audit correlation ID.

Every capability is represented as one of: supported-tested, supported-untested, unsupported, unknown. Unknown is not treated as supported.

## 7. Data ownership

- Core owns configuration schema, module registry, and operation state.
- Security owns policy, secret references, and integrity decisions.
- Recovery Bridge owns normalized recovery-operation state and device-operation audit events.
- Backup service owns backup catalog metadata; encrypted backup payloads are opaque to unrelated modules.
- Plugin manager owns installed plugin metadata and grants.
- UI owns ephemeral presentation state only.
- Cloud/remote providers own transient transport state; credentials are held through the secret service and never exposed to plugins or logs.

## 8. Failure model

Operations use explicit states: created, preflight, awaiting-approval, running, verifying, succeeded, failed, cancelled, partial, recovery-required. A failure must never be reported as success. Non-idempotent operations are not automatically retried. Cancellation is permitted only where the underlying operation can stop safely. A power loss or process crash must leave enough durable metadata to determine whether an operation completed, failed, or requires recovery.

## 9. Versioning

- Public plugin API: semantic versioning with compatibility ranges.
- Internal Core interfaces: versioned by platform release; breaking changes require migration notes.
- Device profiles: schema version plus evidence and validation level.
- Manifest: immutable revision pins for release builds.
- Security policy: versioned and reviewed independently from UI.
- Backup format: explicit format version, authenticated metadata, and migration compatibility rules.

## 10. Architecture acceptance criteria

The architecture is complete when:
1. Every module has one documented owner and responsibility.
2. Dependency direction is acyclic and follows the layer model.
3. No UI or plugin path bypasses Recovery Bridge.
4. All destructive operations require preflight and authorization.
5. Optional services can be disabled without breaking core recovery.
6. Offline operation is defined for every essential workflow.
7. Data ownership and failure states are documented.
8. Plugin API and device profile compatibility are versioned.
9. Licensing/provenance responsibilities are assigned.
10. Implementation and test plans map to every module.

## 11. Implementation status

Architecture baseline: complete as a design specification.
Source implementation: not yet complete.
Device-specific porting: intentionally deferred until the universal platform implementation and device-independent tests are ready.
