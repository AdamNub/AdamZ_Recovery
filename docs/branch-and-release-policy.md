# Branch and Release Policy

## 1. Branch principles

Use a small number of long-lived branches and short-lived review branches. Do not create branches for hypothetical Android versions or devices before a corresponding compatibility line is maintained.

Recommended initial policy:
- `main`: reviewed project baseline and documentation.
- `dev`: active integration, introduced when source development begins.
- `twrp-sync`: temporary or maintained upstream integration work.
- `release/<name>`: release stabilization branches when releases are actually prepared.
- `device/<codename>`: device-specific development branches only where they provide value.

Android platform compatibility should be recorded in manifest names and release metadata. Create long-lived Android-version branches only when the project has a concrete reason and resources to maintain them.

## 2. Change flow

1. Create a focused branch from the appropriate base.
2. Make one logical change per commit where practical.
3. Include provenance for upstream-derived changes.
4. Run relevant build and test checks.
5. Review security, licensing, and device impact.
6. Merge through the project's approved review process.
7. Update manifest pins and provenance records together.

## 3. Release records

Each release should identify:
- Release tag and source date.
- Manifest repository commit.
- Every project repository and pinned commit.
- TWRP upstream revision.
- Android platform baseline.
- Device, vendor, and kernel revisions.
- Toolchain and build configuration.
- Artifact checksums.
- Build, boot, and recovery-operation test results.
- Known limitations.

## 4. Reproducibility

A release must be rebuildable from its recorded manifest and toolchain inputs to the extent supported by the build environment. Any unavailable external input or nondeterministic build step must be documented.

## 5. No premature branch matrix

The project should not create `android-15`, `android-16`, or device branches simply because they are plausible future targets. Select a concrete Android/TWRP baseline and establish compatibility evidence first.
