# Adamz Recovery

**An original, universal Android recovery platform built on the TWRP foundation.**

Adamz Recovery combines a purpose-built recovery platform, a premium Liquid Glass interface, a modular service architecture, and a security-first device integration model. It is designed to remain useful offline and to keep essential recovery operations independent of optional services.

## Project status

The architecture baseline is documented and the project has entered source-foundation implementation and source-workspace bootstrap: a pinned TWRP 12.1 manifest baseline, an Adamz nashc local manifest, a source revision record, and an initialization script are published.

**This is not yet a build-ready Adamz device port or a bootable recovery image.** The nashc AERA tree and RR kernel are synchronized only as references, not as active Adamz device/kernel projects. The source workspace has not yet completed a clean `repo sync` or a device build.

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

## Source workspace

The repository is the durable source of truth for Adamz-owned code and manifests; the full Android/TWRP checkout is reconstructed from upstream projects in a build workspace. A complete 251-project / 47 GiB sync succeeded on an ephemeral GitHub Actions runner on 2026-12-29, but that checkout was not permanently stored in this repository. See [Source of truth and full-checkout policy](docs/source-of-truth-and-checkout-policy.md) for the storage model, provenance requirements, and release gates.

- [Manifest documentation](manifests/README.md)
- [Adamz nashc local manifest](manifests/adamz-nashc.xml)
- [Source revision record](manifests/source-lock.json)
- [Workspace initialization script](scripts/init-nashc-source.sh)
- [Resolved source snapshot capture](scripts/capture-resolved-source.py)
- [Workspace verification](scripts/verify-recovery-source.sh)

Initialize a clean workspace on the Linux build host by running:

```bash
./scripts/init-nashc-source.sh "$HOME/AdamzRecovery-source"
```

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

These documents complete the platform-level architecture specification. They are not implementation evidence: source modules, repositories, tests, and a bootable image remain future engineering work. Device-specific porting remains deferred until the universal platform gates are passed.

## Scope boundary

Adamz Recovery is a recovery environment, not a replacement Android operating system. Full Android compilation belongs on a connected PC or build server, not on the recovery device itself.

## License

License selection is pending. Until a license is added, all rights are reserved by the respective copyright holders. TWRP and other upstream components retain their own licenses.
