# Licensing and Attribution Policy

Adamz Recovery combines original Adamz code with upstream and third-party components. Each component retains its applicable license and attribution obligations.

## Required practices

- Inspect the license of every imported repository and dependency.
- Preserve copyright notices and license headers in source files.
- Include required license texts and notices in source distributions and release artifacts.
- Track modifications to upstream and third-party code.
- Maintain a software bill of materials (SBOM) with component name, origin, version or commit, license, and modification status.
- Review distribution obligations before publishing binaries or source bundles.
- Do not assume the entire Android recovery tree is governed by one license.

## TWRP provenance

The official Team Win recovery source is:
https://github.com/TeamWin/android_bootable_recovery

TWRP files and bundled components may have different licensing conditions. The applicable license must be determined from the actual source files and repository notices at the exact revision being used. Preserve original notices and comply with those terms.

## Third-party components

No third-party library, tool, theme, icon set, font, or copied implementation may be included without recording its source and license. Dependencies must be reviewed for compatibility with the intended distribution model.

## Adamz-authored components

The license for original Adamz components is not selected by this policy. A project-wide license decision must be made explicitly before public source distribution. Until then, do not imply that all repository content is available under a single open-source license.

## Release gate

A release is not ready until the maintainers have reviewed the component inventory, required notices, source availability obligations, and attribution for the exact contents being distributed.

This document is an engineering policy, not legal advice.
