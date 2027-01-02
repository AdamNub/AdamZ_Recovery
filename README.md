# Adamz Recovery

**An original, universal Android recovery platform built on the TWRP foundation.**

Adamz Recovery combines a purpose-built recovery platform, a premium Liquid Glass interface, a modular service architecture, and a security-first device integration model. It is designed to remain useful offline and to keep essential recovery operations independent of optional services.

## Project status

**Universal source-manifest foundation complete (2026-12-30):** the current lock contains 253 universal Android/TWRP projects pinned to immutable 40-character SHAs. GitHub Actions completed a fresh universal-only sync and verified all 253 checkout revisions against the resolved manifest in [run 52749231669](https://github.com/AdamNub/AdamZ_Recovery/actions/runs/52749231669). The two nashc-only repositories remain isolated under `reference/`. The lock is reproducible source provenance, not release approval.

The `main` baseline is tracked in GitHub Actions (Host/Restore validation, Source validation, TWRP UI patch validation, and the Security & Reliability Audit Framework). Historical baseline test counts in older docs (such as the earlier 118-test snapshot) should be read as point-in-time snapshots; always check the current commit's CI runs for exact counts. Android Soong compilation of the Core, TWRP UI, daemon, and declared Android test modules is validated separately.

**Not yet a bootable or release-ready recovery:** no successful full Android Soong build, production recovery runtime composition, recovery image, hardware boot, or destructive-operation validation is claimed. Any device-specific `nashc` material remains reference-only, not an active universal platform build requirement.

## Product principles

- Original Adamz identity and user experience; TWRP is the recovery foundation.
- Premium Liquid Glass interface, electric-blue accent, balanced density, floating dock navigation.
- Offline-first core: internet, cloud accounts, and plugins are never prerequisites for essential recovery.
- Universal by design, with explicit device profiles and hardware/partition validation.
- Security-first authorization, verification, and failure handling.
- Optional capabilities are modular and isolated from the recovery engine.
- **No AI:** no local models, cloud AI services, or AI-dependent features.

## Architecture and engineering documentation

- [System architecture](ARCHITECTURE.md)
- [TWRP foundation strategy](docs/twrp-foundation-strategy.md)
- [Repository structure](docs/repository-structure.md)
- [Manifest strategy](docs/manifest-strategy.md)
- [Universal device-porting standard](docs/device-porting-standard.md)
- [Build pipeline](docs/build-pipeline.md)
- [Validation gates](docs/validation-gates.md)
- [Test strategy](docs/test-strategy.md)
- [Source validation and CI](docs/source-validation.md)
- [Release process](docs/release-process.md)
- [Deferred capabilities and enablement gates](docs/deferred-capabilities.md)

## Source workspace

The repository is the durable source of truth for Adamz-owned code and manifests; the full Android/TWRP checkout is reconstructed from upstream projects in a build workspace. A clean 253-project universal sync succeeded on an ephemeral GitHub Actions runner on 2026-12-30, with all checkout revisions verified against the resolved manifest. The verified universal lock is committed at [platform-source-lock.json](manifests/platform-source-lock.json); the two reference-only nashc projects are recorded separately. The full checkout itself is not committed as one enormous repository. See [Source of truth and full-checkout policy](docs/source-of-truth-and-checkout-policy.md).

- [Manifest documentation](manifests/README.md)
- [Universal platform source lock](manifests/platform-source-lock.json)
- [Universal workspace initialization script](scripts/init-platform-source.sh)
- [Resolved source snapshot capture](scripts/capture-resolved-source.py)
- [Universal workspace verification](scripts/verify-platform-source.sh)
- [Security policy](SECURITY.md) · [Changelog](CHANGELOG.md) · [Notice](NOTICE)

Initialize a clean **universal** workspace on the Linux build host by running:

```bash
./scripts/init-platform-source.sh "$HOME/AdamzRecovery-source"
```

> **Device-port reference only:** `manifests/adamz-nashc.xml`, `manifests/source-lock.json`, and `scripts/init-nashc-source.sh` exist solely as reference-only bootstrap files for future device porting and are **not** required for the universal platform.

The script performs the full Repo synchronization, stages Adamz platform sources, captures the exact commit SHA of every synchronized project, and verifies the required Android/TWRP source projects. The resulting `.repo/adamz-resolved-manifest.xml` and `.repo/adamz-source-lock.json` are workspace provenance artifacts. They are not release approval and do not replace Soong compilation, image packaging, or device validation.

See the manifest documentation for prerequisites, pinned revisions, and current limitations.

## Master platform architecture

The universal platform architecture baseline is documented in:

- [Master source architecture](docs/master-source-architecture.md)
- [Repository catalog and ownership](docs/repository-catalog.md)
- [Module API contracts](docs/module-api-contracts.md)
- [Dependency and trust graph](docs/dependency-and-trust-graph.md)
- [Platform implementation roadmap](docs/platform-implementation-roadmap.md)
- [Customization and UI framework status](docs/customization-and-ui-framework.md)

These documents describe the platform architecture and its implementation boundaries. See [Foundation completion gates](docs/foundation-completion-gates.md) for what is implemented and tested versus what still requires a real Android build and device validation.

## Scope boundary

Adamz Recovery is a recovery environment, not a replacement Android operating system. Full Android compilation belongs on a connected PC or build server, not on the recovery device itself.

## License

Adamz-owned original code is designated for **Apache License 2.0 (Apache-2.0)**. The repository license file, NOTICE, SPDX headers, and third-party license inventory still need to be added and verified before the licensing gate can be marked complete. TWRP, kernel, device-tree, and other upstream or third-party components retain their respective licenses; Apache-2.0 does not override those terms.
