# Source Manifest Strategy

## 1. Tooling

Use the Android `repo` tool and XML manifests to synchronize the complete Adamz Recovery source tree.

The project manifest should live in the `AdamZ_Recovery` coordination repository, under a dedicated directory such as `manifests/`. A manifest repository or manifest branch may be introduced if the project later needs independent release management.

## 2. Manifest responsibilities

The manifest defines:
- Remotes and fetch URLs.
- Project repository names.
- Local checkout paths.
- Exact revisions.
- Project groups and optional components.
- The selected TWRP upstream source.
- Adamz platform and device projects.

## 3. Illustrative XML

The following is a structural example only. `PINNED_COMMIT` is a placeholder and must be replaced with a real, reviewed commit before synchronization.

```xml
<manifest>
  <remote
      name="adamz"
      fetch="https://github.com/AdamNub/" />
  <remote
      name="twrp"
      fetch="https://github.com/TeamWin/" />

  <default
      remote="adamz"
      revision="PINNED_COMMIT"
      sync-j="4" />

  <project
      name="android_bootable_recovery"
      path="bootable/recovery"
      remote="twrp"
      revision="PINNED_TWRP_COMMIT" />

  <project
      name="adamz_core"
      path="platform/adamz/core"
      revision="PINNED_ADAMZ_COMMIT" />

  <project
      name="adamz_ui"
      path="platform/adamz/ui"
      revision="PINNED_ADAMZ_COMMIT" />
</manifest>
```

This is not yet a usable build manifest: the Adamz repositories do not all exist, and the actual compatible TWRP revision has not yet been selected and tested.

## 4. Revision policy

- Pin exact commit SHAs for reproducible release manifests.
- A development manifest may track a named development branch, but must be clearly marked non-reproducible.
- Do not use floating branch heads for release builds.
- Record the manifest commit and every project revision in release provenance.
- Update revisions through reviewed changes, not automatic unreviewed movement.

## 5. Groups and optional projects

Use manifest groups to separate required recovery projects from optional services and development utilities. Essential recovery must synchronize and build without cloud, remote-management, or marketplace components.

Do not make optional features default dependencies of the recovery engine.

## 6. Manifest validation

Before accepting a manifest change:
1. Validate XML syntax.
2. Confirm every remote and project exists and is accessible.
3. Confirm each pinned revision resolves.
4. Confirm project paths do not conflict.
5. Synchronize from a clean checkout.
6. Run the intended build and test checks.
7. Archive the manifest revision with build provenance.

## 7. Security

Never store credentials or tokens in manifest URLs. Use public read-only source URLs where possible. Private source access must be configured through the developer's credential manager, not committed to XML.
