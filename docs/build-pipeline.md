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

Implemented and CI-verified:
- Host CMake build and CTest suite: 57/57 tests passed in [run 52487717279](https://github.com/AdamNub/AdamZ_Recovery/actions/runs/52487717279), including the streaming backup engine, POSIX archive store, verified catalog-backed partition reader, and pinned package-signature verifier.
- nashc device/kernel staging tests and host suite: passed in [run 52486636899](https://github.com/AdamNub/AdamZ_Recovery/actions/runs/52486636899).
- Full pinned Android/TWRP source synchronization: [run 52472546647](https://github.com/AdamNub/AdamZ_Recovery/actions/runs/52472546647) completed successfully, resolving 251 projects and a 47 GiB workspace.
- The bootstrap stages the universal platform/adamz tree, the conservative nashc TWRP device configuration, and the pinned nashc kernel source. It records source revisions and captures a resolved manifest plus a per-project SHA-locked checkout snapshot.

The nashc image workflow now synchronizes the source, compiles the Adamz Soong modules, builds the kernel/recovery image, checks the 128 MiB recovery partition limit, and archives logs and checksums. Its first attempt exposed a shell nounset incompatibility when sourcing Android envsetup; the workflow has been corrected to avoid nounset in Android build shells. A corrected run is queued.

Still pending: successful Android Soong compilation, successful nashc recovery image build, linking the Adamz UI/library into the actual TWRP recovery executable, production archive and install adapters, trusted production authorization, and physical RMX3085 boot/hardware validation. Host tests and source staging are not evidence of a bootable image or safe device operations.

## 9. GitHub-hosted full-source synchronization

The manual workflow `.github/workflows/full-source-sync.yml` runs the existing source bootstrap on a GitHub Actions runner, so a developer does not need a personal Linux workstation. It installs the Android Repo launcher, checks runner capacity, executes the same pinned manifest sync, stages the Adamz platform, captures the resolved manifest and source lock, and uploads the provenance files plus synchronization log.

Run it from **Actions → Adamz full Android/TWRP source sync → Run workflow**. The `runner_label` input defaults to `ubuntu-24.04`; it may be changed only to a runner label actually configured and available to the repository. The workflow enforces a 60 GiB free-space floor before starting. This is a preflight minimum, not a guarantee that the full checkout will fit: Android/TWRP working trees can exceed standard hosted-runner storage. If the default runner fails the capacity gate, a larger GitHub-hosted runner (where available and billable) or another cloud runner is required. Do not weaken the check to make a partial sync appear successful.

The source tree stays on the ephemeral runner and is not uploaded as a GitHub artifact. Only the small resolved manifest, lock file, local manifest and sync log are retained for seven days. This avoids artifact-size limits and prevents accidentally publishing the entire Android source checkout. A successful sync job proves source synchronization and workspace verification only; it does not prove Soong compilation, recovery image creation, or device boot.

## 10. Cloud nashc recovery build

The workflow .github/workflows/nashc-recovery-build.yml runs on relevant nashc device/configuration changes and can also be started manually. It uses the same pinned source bootstrap, stages the device tree and kernel, compiles libadamz_core and libadamz_twrp_ui, then runs the TWRP recoveryimage target. It enforces at least 60 GiB free before synchronization and at least 20 GiB after staging, checks that the resulting image does not exceed 128 MiB, and retains the image, revision stamp, logs and SHA-256 checksum for 14 days.

The initial device fstab is intentionally read-only and omits userdata, raw firmware/control partitions and unverified block aliases. The workflow does not flash the device. Even a successful image build remains a test artifact until its boot image structure and actual RMX3085 hardware behaviour are validated.
