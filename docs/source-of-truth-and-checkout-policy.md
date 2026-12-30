# Source of truth and full-checkout policy

## Purpose

Adamz Recovery uses a split-source model. The Adamz GitHub repository is the maintained project source of truth; the Android/TWRP checkout is a reproducible workspace assembled from upstream repositories by the Android Repo tool.

The complete Android checkout must **not** be copied into this repository as one monolithic Git tree. The upstream projects have independent histories, licenses, remotes, and revision lifecycles. The manifest is the correct mechanism for reconstructing them.

## What belongs in this repository

- Adamz-owned platform modules, tests, documentation, and integration patches.
- Device-port configuration maintained by Adamz.
- Local Repo manifests and machine-readable source-lock metadata.
- Build, staging, verification, and release-provenance scripts.
- Small test fixtures and source-sync evidence.

## What belongs in the synchronized workspace

- Upstream Android, TeamWin, LineageOS, and other dependency checkouts.
- The resolved manifest emitted by Repo.
- A generated lock containing the exact resolved project revisions.
- Build outputs and recovery images, retained as workflow artifacts or release assets rather than committed source.

## Reproducibility requirements

A release candidate is reproducible only when all of the following are recorded together:

1. Adamz bootstrap repository commit.
2. Upstream manifest repository and immutable commit.
3. Local manifest contents and hash.
4. Exact resolved revision for every synchronized Repo project.
5. Repo tool version and sync command/options.
6. Device-tree and kernel source revisions, including whether each is active or reference-only.
7. Build workflow revision, runner image, lunch target, build command, and relevant build environment.
8. Recovery image SHA-256 and image-inspection results.

A branch name is not an immutable revision. Release locks must resolve every required project to a full commit SHA. Any intentionally floating development project must be listed as an exception and must block release promotion.

## Verified source-sync evidence

On 2026-12-30, GitHub Actions run [52749231669](https://github.com/AdamNub/AdamZ_Recovery/actions/runs/52749231669) completed a fresh universal-only Repo synchronization successfully. The run validated the 253-project immutable lock, synchronized the pinned workspace, captured the resolved manifest, and verified all 253 checkout HEADs against their resolved revisions. Its evidence artifact is [adamz-universal-platform-source-evidence](https://github.com/AdamNub/AdamZ_Recovery/actions/runs/52749231669/artifacts/18242175229).

This proves that a clean 253-project universal checkout was synchronized and revision-verified in that run. It does **not** mean the workspace is permanently stored in this repository or that the source lock is release-approved. The runner workspace was temporary; the durable outputs are the bootstrap repository and the small provenance/evidence files uploaded by workflows.

The current nashc build workflow performs a fresh source sync before configuring and compiling. A successful sync is a prerequisite, not proof of a successful recovery build.

## Storage and retention policy

- Keep source code in its owning Git repositories.
- Keep the manifest and generated lock in version control when they are small and reviewable.
- Upload resolved manifests, lock JSON, logs, and checksums as workflow artifacts.
- Upload recovery images as build artifacts; publish release assets only after review and device validation.
- Do not attempt to store a multi-gigabyte Android checkout as a GitHub Actions artifact or commit it to the bootstrap repository.
- Do not claim a source workspace is persistent unless a durable storage destination and retention policy have been verified.

## Current limitations

The current manifest metadata explicitly marks the nashc bootstrap as not release-locked. Several inherited upstream projects still use branch-based revisions, and the active nashc device/kernel integration remains under validation. A clean sync and host tests do not establish hardware compatibility.

## Promotion gates

The source workspace can be called release-reproducible only after:
- every required project has an immutable, resolvable revision;
- project paths and remotes are validated from a clean workspace;
- the resolved lock is captured and retained;
- the complete build succeeds from that lock;
- the image passes structural and size checks; and
- the target device boots and passes the defined recovery test plan.
