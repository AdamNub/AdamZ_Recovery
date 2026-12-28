# Step 2 — TWRP Foundation and Upstream Strategy

**Document:** TWRP Foundation Strategy v1.0  
**Status:** Design baseline  
**Purpose:** Define how Adamz Recovery uses TWRP without becoming a superficial rebrand or an unmaintainable patch pile.

## 1. Foundation decision

Adamz Recovery uses TWRP as its underlying recovery foundation. TWRP supplies established recovery capabilities; Adamz owns the product identity, interface, platform framework, service architecture, security coordination, and optional ecosystem.

This is a new Adamz platform, not an AERA rebrand and not merely a TWRP theme replacement.

## 2. Layered integration model

The intended relationship is:

1. **Adamz product layer:** original UI, navigation, dashboards, workflows, and user-facing services.
2. **Adamz integration layer:** stable APIs, operation coordination, device capability checks, security policy enforcement, and adapters.
3. **TWRP foundation:** supported recovery execution primitives, including partition handling, mounting, package installation, backup/restore capabilities, and recovery utilities.
4. **Device and kernel layer:** device-specific kernel, drivers, partition layout, boot/recovery configuration, and vendor integration.

The UI must not directly perform privileged raw partition operations. Privileged requests pass through platform interfaces, validation, authorization, and the recovery engine.

## 3. Reuse versus original implementation

| Area | Strategy |
|---|---|
| Partition management | Reuse TWRP foundation; add Adamz validation and coordination |
| Mounting and filesystems | Reuse supported TWRP capabilities |
| ZIP/package installation | Reuse execution primitives; create original Adamz workflow and UI |
| Backup and restore | Reuse core primitives; develop Adamz Vault format and workflows separately |
| Recovery logs | Reuse underlying logging where suitable; build Adamz diagnostics |
| Display and touch | Reuse appropriate device integration |
| UI and navigation | Original Adamz implementation |
| Plugin system | Original Adamz framework and permission model |
| Cloud and remote management | Original optional Adamz services |
| Update Center | Original Adamz service with verified packages |
| Security coordination | Adamz policy and authorization layer around privileged operations |

Reusing a capability does not mean copying code without checking its API, license, compatibility, or security properties.

## 4. Upstream source strategy

The official Team Win recovery source is identified at https://github.com/TeamWin/android_bootable_recovery and the project site is https://twrp.me/.

The project should:
- Keep an explicit upstream remote and record its URL.
- Pin the exact upstream commit used by each build baseline.
- Track upstream-derived code separately from Adamz-authored code.
- Keep Adamz-specific changes in reviewable, purpose-labelled commits or patches.
- Prefer adapters and new functions over invasive upstream edits.
- Periodically integrate upstream fixes through a reviewed update process.
- Run build, boot, device, and recovery-operation tests after every baseline update.
- Record any upstream changes that are intentionally not adopted and why.

Do not import unrelated recovery-project code as if it were official TWRP upstream. External code may be evaluated separately, with provenance, compatibility, and license review.

## 5. Stable integration boundary

Adamz components should depend on documented recovery operations rather than TWRP UI internals or private implementation details wherever practical.

The integration boundary should eventually cover:
- Device and partition capability queries.
- Mount and unmount requests.
- Package installation requests and results.
- Backup and restore requests.
- Reboot and recovery lifecycle operations.
- Structured progress, status, and error reporting.
- Cancellation and partial-failure semantics where safe.

Exact API signatures, threading rules, and process boundaries are deferred to implementation design. This document does not claim these APIs already exist.

## 6. Source boundaries

The proposed conceptual source separation is:

```text
platform/
  adamz-core/
  adamz-ui/
  adamz-security/
  adamz-services/
recovery/
  twrp-upstream/
  adamz-integration/
device/
  device-adapters/
vendor/
  adamz/
build/
  manifests/
  scripts/
docs/
```

This is illustrative only. Step 3 will decide actual repositories, manifest projects, branches, and directory layout.

## 7. Compatibility policy

- Record the Android platform baseline and exact TWRP revision.
- Do not assume a newer TWRP revision is automatically compatible with every device tree.
- Keep device-specific changes in device integration unless a generic upstream fix is justified.
- Verify partition layout, boot image format, encryption behavior, and recovery environment per target.
- Never declare compatibility based only on a successful compilation.

## 8. Release provenance

Each release should record:
- TWRP upstream URL and commit.
- Adamz source revision.
- Device tree and vendor revisions.
- Kernel source and revision where applicable.
- Build configuration and toolchain.
- Third-party dependency versions and licenses.
- Test results and known limitations.

## 9. Non-goals

- Replacing TWRP's recovery engine before a proven alternative exists.
- Depending on TWRP's original UI as Adamz's permanent product interface.
- Mixing random AERA, OrangeFox, or other recovery patches into the upstream baseline without review.
- Hiding upstream origins or removing required notices.
- Claiming implementation, security certification, or device compatibility from architecture documentation alone.

## 10. Completion criteria

- [x] TWRP selected as the recovery foundation.
- [x] Adamz product and integration layers separated conceptually.
- [x] Reuse-versus-original ownership documented.
- [x] Upstream tracking and patch-maintenance rules defined.
- [x] Licensing and provenance requirements documented.
- [ ] Exact upstream commit selected — source checkout step.
- [ ] Build integration validated — later implementation step.
