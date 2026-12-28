# Adamz Recovery Repository Catalog

Status: proposed repository map; repositories are not all created.

The central `AdamZ_Recovery` repository remains the project coordination, architecture, manifest, and release-policy repository. It is not intended to contain every Android platform source project.

| Repository | Checkout path | Responsibility | Dependencies |
|---|---|---|---|
| `AdamZ_Recovery` | manifest/docs coordination | Architecture, manifests, source locks, policies, release metadata | None |
| `android_recovery_adamz` | `bootable/recovery` or integration overlay | TWRP integration fork/patches, only if upstream fork is required | TWRP upstream |
| `adamz_core` | `platform/adamz/core` | Lifecycle, module registry, event bus, operation coordinator, config, diagnostics | Recovery bridge contracts |
| `adamz_recovery_bridge` | `platform/adamz/recovery-bridge` | Privileged operation broker and TWRP adapter boundary | TWRP, device adapter |
| `adamz_security` | `platform/adamz/security` | Authorization, policy, integrity, secret handling, audit | Core contracts |
| `adamz_storage` | `platform/adamz/storage` | Storage discovery, file operations, archives, backup catalog | Core, bridge, security |
| `adamz_network` | `platform/adamz/network` | Network lifecycle and transport abstractions | Core, security |
| `adamz_backup` | `platform/adamz/backup` | Backup orchestration, format, verification and restore catalog | Storage, security, bridge |
| `adamz_update` | `platform/adamz/update` | Update metadata, package verification, user-approved update workflow | Network, security, bridge |
| `adamz_remote` | `platform/adamz/remote` | PC Bridge and authenticated remote sessions | Network, security, core |
| `adamz_plugin_runtime` | `platform/adamz/plugin-runtime` | Plugin loading, manifest validation, permission broker, lifecycle | Core, security |
| `adamz_ui` | `ui/adamz` | Liquid Glass UI, navigation, workflows, design system | Core service contracts |
| `adamz_plugin_sdk` | `sdk/plugin-api` | Public plugin interfaces, examples, compatibility rules | Stable Core APIs |
| `adamz_developer_studio` | `developer/studio` | On-device developer tools and external build orchestration | Core, bridge, SDK |
| `android_device_adamz_common` | `device/adamz/common` | Shared device profile schema and common adapter support | Core/bridge contracts |
| `adamz_build` | `tools/adamz` | Build helpers, CI, source validation, packaging, SBOM | Manifest and source projects |

Device-specific repositories are created only during the later port phase:
- `android_device_adamz_<codename>`
- `android_vendor_adamz_<codename>`
- `android_kernel_adamz_<codename>` only if Adamz maintains a kernel fork; otherwise use the selected upstream/device kernel source.

## Repository rules

1. Do not create empty repositories merely to reserve names.
2. Create a repository when its ownership boundary and first useful implementation are ready.
3. Keep upstream TWRP history and license notices intact.
4. Prefer a small, reviewable integration patch layer over a broad undocumented fork.
5. Every repository has README, license/provenance notice, owners, supported branch policy, and tests appropriate to its role.
6. Release manifests pin immutable commits for every project.
7. No device-specific source is presented as universal common code.
8. Shared interfaces are versioned and tested independently.
9. Security-sensitive repositories require mandatory review and threat-model updates.
10. The central repository records the exact repository inventory and release lock.

## Creation order

Create repositories in dependency order: recovery bridge contracts and Core; Security; Storage and Backup; UI; Network and Update; Plugin runtime and SDK; Remote; Developer Studio; build automation. The actual TWRP integration repository is created only after upstream license and patch strategy review confirms whether a fork is necessary.
