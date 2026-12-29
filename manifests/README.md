# Adamz Recovery source manifests

Two separate bootstrap paths are maintained:

- **Universal platform:** [adamz-platform.xml](adamz-platform.xml) and [platform-source-lock.json](platform-source-lock.json). This imports only the pinned TWRP recovery engine and vendor build configuration. It does not add an Adamz device tree or device kernel.
- **nashc engineering reference:** [adamz-nashc.xml](adamz-nashc.xml) and [source-lock.json](source-lock.json). This additionally checks out AERA nashc and RR kernel repositories under `reference/` only.

## Universal platform checkout

From a clone of this repository:

```bash
bash scripts/init-platform-source.sh
```

Or provide a clean workspace:

```bash
bash scripts/init-platform-source.sh "$HOME/AdamzRecovery-platform"
```

This initializes the pinned TWRP AOSP manifest, adds the universal overlay, synchronizes the complete upstream workspace, stages `platform/adamz`, captures every resolved project SHA, and verifies required Android/TWRP projects.

The Android Repo checkout is reconstructed from upstream repositories; it is not committed as one enormous Git repository. GitHub Actions retains only small source-provenance evidence artifacts, while the full checkout lives on the runner for that job.

## Current lock status

Both bootstrap locks are intentionally marked incomplete. The upstream TWRP manifest still inherits branch-based TeamWin/LineageOS revisions and `phhusson/vendor_lptools` master. A resolved workspace snapshot records the exact SHAs actually checked out, but does not by itself constitute a reviewed release lock. The platform release lock still requires review of all project revisions, licenses, provenance, and build compatibility.

The universal base currently pins:

- TWRP AOSP manifest commit `6dc117d9cbd08430daa16db2013560e1c4017fa8` (TWRP 12.1 baseline)
- `android_bootable_recovery` commit `5c3d206a5eeb3d446bcda8248a405a4b278bab5c`
- `android_vendor_twrp` commit `664ac3aa7a569d28d902734c741a629a59bab32d`

## Safety and scope

A successful sync proves source acquisition, not Android compilation, integration, release readiness, or device compatibility. Do not flash artifacts from either bootstrap. Device-specific trees and kernels belong to later device-port manifests, after the universal platform release-candidate gate.
