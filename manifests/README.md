# Adamz Recovery source manifest

## Current manifest status

This repository now contains a **bootstrap local manifest** for the first nashc engineering workspace. It is not yet a release-locked, build-ready Adamz Recovery manifest.

The selected upstream base is the public TWRP AOSP manifest at:

- Repository: https://github.com/minimal-manifest-twrp/platform_manifest_twrp_aosp
- Branch: `twrp-12.1`
- Pinned manifest commit: `6dc117d9cbd08430daa16db2013560e1c4017fa8`
- AOSP platform tag in its default manifest: `android-12.1.0_r4`

The local overlay is [adamz-nashc.xml](adamz-nashc.xml). It pins the TWRP recovery engine and TWRP vendor project to reviewed commit IDs, and imports the existing AERA device tree and RR kernel only under `reference/`. The bootstrap performs an unrestricted manifest sync (it does not apply a reduced repo group selection), stages Adamz platform sources, then runs `scripts/verify-recovery-source.sh` to check required Android/TWRP projects and repo registration.

## Initialize a clean workspace

From a clone of this repository, run:

```bash
./scripts/init-nashc-source.sh
```

Or supply a workspace path:

```bash
./scripts/init-nashc-source.sh "$HOME/AdamzRecovery"
```

The script requires the Android `repo` launcher and Git. It initializes the pinned upstream manifest, installs the Adamz local overlay, and synchronizes the workspace.

## What is included

| Source | Workspace path | Purpose |
|---|---|---|
| TWRP AOSP manifest | `.repo/manifests` | Android/TWRP source baseline |
| TeamWin recovery | `bootable/recovery` | Recovery engine |
| TeamWin vendor | `vendor/twrp` | TWRP build configuration |
| Existing AERA nashc tree | `reference/device/realme/nashc-aera` | Read-only porting reference |
| Existing nashc kernel | `reference/kernel/realme/nashc-rr17` | Kernel source reference |

The reference projects are intentionally not placed at `device/realme/nashc` or `kernel/realme/nashc`. The existing device tree is AERA-specific and the kernel branch is maintained for the RR Android 17 ROM. Neither has been approved as the Adamz recovery implementation.

## Not included yet

- A new `android_device_adamz_nashc` repository and real Adamz device tree.
- A recovery-specific vendor/device dependency set.
- A validated Trustonic recovery decryption implementation.
- A complete immutable lock of every upstream TeamWin and LineageOS project.
- A clean `repo sync` result and successful nashc recovery build.

A full 251-project / 47 GiB source synchronization was successfully completed on an ephemeral GitHub Actions runner on 2026-12-29 (run [52472546647](https://github.com/AdamNub/AdamZ_Recovery/actions/runs/52472546647)). The checkout was temporary; this is evidence that synchronization completed, not evidence of a permanently retained workspace or a release-ready build.

The upstream manifest still contains branch-based TeamWin/LineageOS project revisions. The two core TeamWin projects above and the Adamz reference projects are pinned, but this is not yet a fully reproducible release lock. Workspace verification confirms that the required projects exist and are registered; it does not turn moving upstream references into immutable release pins.

## Compatibility warning

The selected public TWRP baseline is Android 12.1. The nashc reference tree currently comes from a separate AERA Android 16.0 workspace, while the kernel reference is from the RR Android 17 branch. These are source references only; they do not establish cross-version compatibility. The Adamz device tree must be ported and validated against the selected TWRP baseline before building or flashing.

Do not flash an image produced from this bootstrap workspace. It is a source synchronization starting point, not a validated device build.

## Next acceptance criteria

1. Create and review the Adamz-specific nashc device repository.
2. Port only the required recovery configuration from the AERA reference.
3. Select the exact kernel strategy and required vendor blobs.
4. Pin all remaining upstream project revisions in a release manifest.
5. Run a clean sync and pass the source-workspace verifier.

7. Integrate the Adamz library and native adapters into the recovery executable, then run a real Android Soong build.
8. Complete target product/lunch integration, image packaging, image inspection, and controlled boot validation.
