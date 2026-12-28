# Contributing to Adamz Recovery

Adamz Recovery is in its architecture phase. Contributions should preserve the product's approved boundaries and clearly distinguish proposals from implemented behavior.

## Before contributing

- Read [ARCHITECTURE.md](ARCHITECTURE.md) and the documents in `docs/`.
- Keep essential recovery independent of internet, cloud accounts, and plugins.
- Do not introduce AI features or AI dependencies.
- Keep TWRP-derived changes identifiable and document their upstream origin.
- Do not claim device compatibility without documented validation on the target hardware.

## Proposed changes

For architecture changes, explain the problem, affected components, security implications, offline behavior, failure modes, and migration impact. For implementation changes, include build/test evidence and identify the devices and configurations tested.

## Security reports

Do not publish exploitable vulnerabilities or secrets in public issues. Provide a minimal report through a maintainer-approved private channel when one is available.

## Project status

The current documentation is a design baseline. APIs, cryptographic formats, plugin isolation, update signing, and device-porting contracts are not yet finalized.
