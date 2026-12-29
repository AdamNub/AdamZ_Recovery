# Adamz Recovery — Build Pipeline

## 1. Purpose and status

This document defines the intended build process. The repository now includes an executable source-bootstrap and platform-staging path, but it is not yet a complete Android recovery build system and does not currently claim to produce a bootable image.

A build is accepted only when its source revisions, configuration, environment, outputs, and validation results can be reconstructed.

## 2. Build stages

1. **Select a build manifest** — choose a reviewed manifest revision with exact project commit pins.
2. **Validate source inputs** — verify remotes, revisions, project paths, licenses, and required source availability.
3. **Prepare the host** — check the supported Linux distribution, required packages, disk space, memory, filesystem capacity, and build tools.
4. **Configure the target** — select an explicitly supported device profile and build variant. Unknown device identity or missing critical configuration is a hard stop.
5. **Stage and build the recovery components** — bootstrap the pinned TWRP source, stage platform/adamz into the Android source tree, then compile the recovery foundation, Adamz integration, and selected device adapters.
6. **Package the image** — assemble the ramdisk, recovery binary, device-specific kernel/DTB components, and required metadata using the target's verified boot-image format.
7. **Inspect the artifact** — validate image structure, expected contents, partition-size limits, and cryptographic checksum.
8. **Run validation gates** — execute static, packaging, boot, and device tests appropriate to the claimed support level.
9. **Archive provenance** — record source pins, configuration, tool versions, logs, checksums, test outcomes, and known limitations.

## 3. Reproducibility requirements

Every candidate build must record:
- Manifest repository, branch or tag, and exact commit.
- Every synchronized project's exact commit SHA.
- TWRP upstream base revision and Adamz patch revisions.
- Adamz platform source commit (recorded by the staging script).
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

The build system should place outputs in a predictable per-target directory, separating:
- Final flashable or bootable image artifacts.
- Intermediate images and ramdisk contents.
- Build logs.
- Machine-readable build provenance.
- Validation reports.

## 8. Current implementation status

Implemented and CI-verified: host CMake build and CTest suite (53/53 tests in [run 52466195931](https://github.com/AdamNub/AdamZ_Recovery/actions/runs/52466195931)), canonical Android Soong source/test declarations, manifest/source validation, and GitHub Actions host validation. The bootstrap now stages the universal platform/adamz tree at the Android workspace's platform/adamz path, records its source revision, and captures a resolved manifest plus a per-project SHA-locked checkout snapshot under `.repo/`. The snapshot verifies every checked-out project HEAD against the resolved manifest and is explicitly not release-approved.

Still pending: review and approve the captured full-source revision set, actual Android Soong compilation in the synchronized workspace, linking the Adamz library and native adapters into the TWRP recovery executable, complete target lunch/device integration, packaging rules, successful image build, and hardware validation. Staging and host CI are not evidence of an Android build or a bootable image.

## 9. GitHub-hosted full-source synchronization

The manual workflow `.github/workflows/full-source-sync.yml` runs the existing source bootstrap on a GitHub Actions runner, so a developer does not need a personal Linux workstation. It installs the Android Repo launcher, checks runner capacity, executes the same pinned manifest sync, stages the Adamz platform, captures the resolved manifest and source lock, and uploads the provenance files plus synchronization log.

Run it from **Actions → Adamz full Android/TWRP source sync → Run workflow**. The `runner_label` input defaults to `ubuntu-24.04`; it may be changed only to a runner label actually configured and available to the repository. The workflow enforces a 60 GiB free-space floor before starting. This is a preflight minimum, not a guarantee that the full checkout will fit: Android/TWRP working trees can exceed standard hosted-runner storage. If the default runner fails the capacity gate, a larger GitHub-hosted runner (where available and billable) or another cloud runner is required. Do not weaken the check to make a partial sync appear successful.

The source tree stays on the ephemeral runner and is not uploaded as a GitHub artifact. Only the small resolved manifest, lock file, local manifest and sync log are retained for seven days. This avoids artifact-size limits and prevents accidentally publishing the entire Android source checkout. A successful sync job proves source synchronization and workspace verification only; it does not prove Soong compilation, recovery image creation, or device boot.
