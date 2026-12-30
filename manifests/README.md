# Adamz Recovery source manifests

Two separate bootstrap paths are maintained:

- **Universal platform:** [adamz-platform.xml](adamz-platform.xml) and [platform-source-lock.json](platform-source-lock.json). This pins the TWRP/AOSP source projects without importing the nashc reference device tree or kernel.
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

The initializer:

1. Initializes the pinned TWRP AOSP manifest.
2. Installs the device-independent overlay marker.
3. Generates `.repo/local_manifests/adamz-platform-revisions.xml` from every project in [platform-source-lock.json](platform-source-lock.json).
4. Synchronizes the complete workspace at immutable 40-character project SHAs.
5. Stages `platform/adamz`, captures the resolved project snapshot, and verifies the required Android/TWRP projects.

The current universal lock contains **253 immutable project pins**. GitHub Actions run [52749231669](https://github.com/AdamNub/AdamZ_Recovery/actions/runs/52749231669) completed a fresh universal-only sync on 2026-12-30 and verified that all 253 checkout HEADs matched the resolved manifest. The full resolved snapshot accounts for 255 projects when the two separately tracked nashc reference projects are included. The source evidence artifact is available [here](https://github.com/AdamNub/AdamZ_Recovery/actions/runs/52749231669/artifacts/18242175229). The full Android/TWRP checkout is reconstructed from upstream repositories; it is not committed as one enormous Git repository.

## Lock and release status

The project lock records exact source revisions so the same source snapshot can be reconstructed. **A complete SHA lock is not the same as release approval.** Licensing review, upstream provenance review, Soong compilation, recovery image packaging, and hardware validation remain separate gates. The lock therefore keeps `release_lock_complete` false until those reviews are complete.

The universal base is TWRP 12.1. Device-specific trees and kernels belong to later device-port manifests, after the universal platform integration gates are passed.

## Safety and scope

A successful sync proves source acquisition and exact checkout revisions, not Android compilation, integration, release readiness, or device compatibility. Do not flash artifacts from either bootstrap. Device-specific trees and kernels are intentionally excluded from the universal platform checkout.
