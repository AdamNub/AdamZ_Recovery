# Adamz Recovery — Build Pipeline

## 1. Purpose and status

This document defines the intended build process. It is a design specification, not an executable build system. No claim is made that the current repository can produce a recovery image.

A build is accepted only when its source revisions, configuration, environment, outputs, and validation results can be reconstructed.

## 2. Build stages

1. **Select a build manifest** — choose a reviewed manifest revision with exact project commit pins.
2. **Validate source inputs** — verify remotes, revisions, project paths, licenses, and required source availability.
3. **Prepare the host** — check the supported Linux distribution, required packages, disk space, memory, filesystem capacity, and build tools.
4. **Configure the target** — select an explicitly supported device profile and build variant. Unknown device identity or missing critical configuration is a hard stop.
5. **Build the recovery components** — compile the recovery foundation, Adamz integration, device adapters, and only the optional modules selected for that build.
6. **Package the image** — assemble the ramdisk, recovery binary, device-specific kernel/DTB components, and required metadata using the target's verified boot-image format.
7. **Inspect the artifact** — validate image structure, expected contents, partition-size limits, and cryptographic checksum.
8. **Run validation gates** — execute static, packaging, boot, and device tests appropriate to the claimed support level.
9. **Archive provenance** — record source pins, configuration, tool versions, logs, checksums, test outcomes, and known limitations.

## 3. Reproducibility requirements

Every candidate build must record:
- Manifest repository, branch or tag, and exact commit.
- Every synchronized project's exact commit SHA.
- TWRP upstream base revision and Adamz patch revisions.
- Device profile ID and revision.
- Kernel source revision, configuration, and build output identity.
- Host OS, architecture, relevant package versions, compiler/toolchain versions, and build command.
- Build variant and enabled optional modules.
- Output artifact names, sizes, and SHA-256 hashes.

Release builds must use immutable revision pins. A moving branch may be used for development only when the resulting build is clearly labelled non-release.

## 4. Environment and toolchain policy

The project must publish a tested host dependency list and toolchain selection before declaring a build environment supported. Do not guess or silently upgrade compiler versions. Changes to build tools must be reviewed and validated against the reference target.

Builds should run from a clean, isolated workspace. Cache reuse is allowed only when it cannot conceal stale generated configuration or artifacts. A clean-build verification must be performed for release candidates.

## 5. Device configuration

A build target must resolve to one device profile. The profile must explicitly define verified boot-image packaging, kernel/DTB inputs, recovery fstab, partition layout assumptions, supported filesystems, and hardware adapters.

Do not derive destructive-operation targets from guessed partition names, stale ROM output, or image-size declarations alone. Runtime mapping and capacity must be validated on the device before any write operation is enabled.

## 6. Build failure policy

- Stop on missing required projects, unresolved revisions, configuration conflicts, compiler errors, packaging errors, or failed integrity checks.
- Preserve complete logs and the exact failing command.
- Do not publish a failed or incomplete output as a release.
- Do not hide errors by disabling checks or substituting unverified prebuilts.
- A build that succeeds but fails device validation remains a test artifact, not a supported release.

## 7. Output layout

The eventual build system should place outputs in a predictable per-target directory, separating:
- Final flashable or bootable image artifacts.
- Intermediate images and ramdisk contents.
- Build logs.
- Machine-readable build provenance.
- Validation reports.

The exact directory names are implementation decisions and must be consistent across local and CI builds.

## 8. Current implementation status

Implemented and CI-verified: a host CMake build/test target (32/32 CTest tests passed), canonical Android Soong library declaration and complete CMake-to-Soong source/test coverage, source/manifest validator with remote commit verification, and GitHub Actions host-validation workflow ([run 52308641232](https://github.com/AdamNub/AdamZ_Recovery/actions/runs/52308641232)). Still pending: a complete release-ready manifest, tested host dependency/toolchain matrix, target lunch/configuration integration, Android recovery packaging rules, successful Android Soong/device build, and a bootable Adamz Recovery image.
