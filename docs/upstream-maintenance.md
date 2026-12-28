# Upstream Maintenance Policy

## Source of truth

Use the official Team Win recovery source:
https://github.com/TeamWin/android_bootable_recovery

The project website is https://twrp.me/.

Do not treat a third-party fork as official upstream. Third-party code can be considered only through an explicit review of origin, changes, compatibility, security, and license.

## Baseline pinning

Every build baseline must record:
- Upstream repository URL.
- Exact upstream commit SHA.
- Android platform branch or baseline.
- Required companion project revisions.
- Adamz patch or integration revision.

Never rely on a moving branch name alone to reproduce a release.

## Patch discipline

- Keep each logical Adamz change in a focused commit.
- Identify whether a change is upstream-derived, Adamz-authored, or third-party.
- Prefer new adapters and interfaces over invasive upstream edits.
- Document why each upstream file modification is necessary.
- Preserve attribution and license headers.
- Avoid force-pushing shared release history.

## Updating upstream

1. Review upstream changes since the pinned baseline.
2. Identify relevant fixes and breaking changes.
3. Integrate changes in a dedicated update branch.
4. Resolve conflicts while preserving provenance.
5. Build all supported targets.
6. Test boot, mounting, installation, backup/restore, reboot, and failure paths.
7. Publish a revision report and update the baseline record.

## Release record

A release must include a machine-readable or clearly structured provenance record containing source revisions, device configuration, toolchain details, dependencies, license inventory, and test evidence.
