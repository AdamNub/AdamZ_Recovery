# Step 3 — Repository Structure

**Document:** Repository Structure v1.0  
**Status:** Proposed architecture; repository creation and source implementation are not implied.

## 1. Repository model

Adamz Recovery will use a manifest-controlled multi-repository source model. Developers synchronize one coherent working tree with the Android `repo` tool, while individual components remain independently versioned and maintainable.

The existing `AdamZ_Recovery` repository remains the project coordination repository for documentation, manifests, release records, and contribution guidance.

## 2. Proposed repository responsibilities

| Repository | Responsibility |
|---|---|
| `AdamZ_Recovery` | Manifest, documentation, project coordination, release provenance |
| `android_recovery_adamz` | TWRP-derived recovery integration and Adamz recovery adapters |
| `adamz_core` | Platform APIs, service lifecycle, events, operation coordination |
| `adamz_ui` | Original Adamz interface, navigation, dashboards, workflows |
| `adamz_security` | Authorization, verification, trust policy, audit interfaces |
| `adamz_services` | Optional updater, cloud, remote-management service integrations |
| `adamz_plugins` | Plugin metadata, lifecycle, permissions, compatibility framework |
| `android_device_adamz_common` | Shared device adapters and common recovery configuration |
| `android_device_adamz_nashc` | Realme 8 4G (RMX3085/nashc) device configuration |
| `android_vendor_adamz_nashc` | Device-specific vendor integration |
| `android_kernel_adamz_nashc` | Kernel source or a controlled kernel integration, subject to licensing and source strategy |
| `adamz_build` | Build configuration, helper scripts, validation tooling |

These names and boundaries are proposed. Create repositories only when their ownership, dependencies, licensing, and build integration are understood. Avoid creating empty repositories merely to fill out the list.

## 3. Local checkout layout

The intended synchronized source tree is:

```text
AdamzRecovery/
  .repo/
  bootable/recovery/
  platform/adamz/core/
  platform/adamz/ui/
  platform/adamz/security/
  platform/adamz/services/
  platform/plugins/
  device/adamz/common/
  device/adamz/nashc/
  vendor/adamz/nashc/
  kernel/adamz/nashc/
  build/adamz/
  docs/
```

The manifest maps each Git project into its local path. The layout should remain compatible with Android build-system expectations and TWRP's required paths. It is a target layout, not a claim that all paths currently exist.

## 4. Boundaries

- Keep upstream TWRP provenance distinguishable from Adamz integration.
- Keep device-specific configuration out of generic platform modules.
- Keep shared device behavior in common adapters only when multiple devices genuinely share it.
- Keep secrets, signing keys, and private credentials out of Git.
- Keep generated build output out of source repositories.
- Do not copy existing RR or AERA repositories wholesale into Adamz. Reuse should be reviewed file-by-file for provenance, licensing, compatibility, and necessity.

## 5. Repository creation sequence

1. Maintain the current coordination repository.
2. Establish and validate the manifest repository structure.
3. Create the recovery integration repository when its upstream baseline is selected.
4. Create platform repositories when their APIs and ownership are sufficiently defined.
5. Add common and reference-device repositories during device-porting work.
6. Add optional service and plugin repositories only when there is an implemented component to maintain.

## 6. Monorepo versus multi-repo

A single Git repository is simpler for a small standalone application, but Android recovery source normally integrates many independently maintained projects. A manifest-controlled multi-repository model provides clearer upstream tracking, device-specific versioning, and reproducible source synchronization.

The manifest provides the unified developer entry point; it does not require users to manually clone every component.
