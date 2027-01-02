# Changelog

All notable changes to Adamz Recovery are documented in this file. Format loosely follows [Keep a Changelog](https://keepachangelog.com/en/1.1.0/) and Semantic Versioning (`MAJOR.MINOR.PATCH`).

## [Unreleased]

### Security & Hardening
- Added `O_NOFOLLOW` to parent-directory `open()` calls before `fsync()` in `posix_backup_schedule_store.cpp`, `posix_theme_profile_store.cpp`, `installation_history.cpp`, and `crash_report_formatter.cpp`.
- Rejected hard-linked sources (`st_nlink != 1`) in `SafeCopyFileAt` (`FS-HARDLINK-001`).
- Documented intentional best-effort temp-file cleanup `unlink()`/`unlinkat()` calls and kernel-owned `/sys/block` symlink reads (`adamz-audit-allow` annotations).
- Added `SECURITY.md`, `NOTICE`, `scripts/generate-sbom.py`, user/installation guide, known-limitations/troubleshooting guide, and release-qualification checklist.

### Diagnostics & CI (integrated on `main`)
- Reopened ROM spool directory descriptor with independent file offset during retention scans (`798e90c`).
- Recognized complete `.azdr` ROM diagnostic archive files during retention enforcement (`ee14275`).
- Enforced sequential Host → Source → Soong CI validation workflow ordering (`7e27ee3`).

### Platform Foundation Modules (prior milestones)
- Core platform modules (`libadamz_core`), TWRP UI bridge (`libadamz_twrp_ui`), and ROM diagnostics core/daemon (`libadamz_rom_diagnostics_core`, `adamz-rom-diagnostics`).
- Package catalog/header inspector, installation history, localization/locale packs, hardware info/Linux probe, crash report formatter, reboot manager, storage overview/file manager presenter/safe POSIX file ops, backup scheduler/store, remote transport controls/terminal session, theme presets/codec.
- Device framework verification, slot topology, block mapping probe, sysfs reader, signed profile bundles, trust store persistence, and guarded recovery bridge.

## Pending Release Criteria
No tagged production release exists yet. See `docs/release-qualification-checklist.md` for remaining qualification gates.
