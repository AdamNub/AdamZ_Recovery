# User & Installation Guide (Pre-Release / Developer Preview)

> **Important:** Adamz Recovery does not yet have a qualified production release image. Do **not** flash unverified experimental builds onto a daily-driver device.

## 1. What Is Ready vs Experimental

| Area | Status | Notes |
|---|---|---|
| Core C++17 / POSIX platform libraries | Host-tested | Validated on Linux x86_64 CI (`CMake` + `CTest`). |
| Diagnostics spool, retention & importer | Host-tested | ROM-side daemon (`adamz-rom-diagnostics`) supports Android API 24+ via `/dev/urandom` fallback below API 28; Android SELinux and installer handoff still required. |
| TWRP theme & UI patches (`ui/adamz/patches/`) | Patch-validated | Full native XML wiring for newer modules is still in progress. |
| File & partition restore | **Disabled (fail-closed)** | Gated pending crash-consistency, journaling, and real-device qualification. |
| Encrypted backups | **Deferred** | Crypto suite, KDF, and recovery-key design review pending. |
| Device recovery image (`nashc`) | **Experimental** | Manual workflow only; hardware/power-loss testing required before release. |

## 2. Host Development Setup

### Prerequisites (Ubuntu 24.04 x86_64 recommended)
- `git`, `python3`, `cmake`, `ctest`, `g++` or `clang++`, `make` or `ninja`
- For full Android/TWRP Soong builds: `repo`, `ca-certificates`, ≥ 60 GiB free disk, ≥ 16 GiB RAM + swap.

### Build & Test Host Modules

```bash
python3 scripts/validate-adamz-tree.py
cmake -S platform/adamz/core -B build/adamz-host -DADAMZ_BUILD_TESTS=ON -DADAMZ_BUILD_FUZZERS=OFF -DCMAKE_BUILD_TYPE=Debug
cmake --build build/adamz-host --parallel 2
ctest --test-dir build/adamz-host --output-on-failure --parallel 2
```

### Generate Software Bill of Materials (SBOM)

```bash
python3 scripts/generate-sbom.py --out build/adamz-sbom.json
```

## 3. Android / TWRP Build Overview

Full workspace sync and Soong/image builds are documented in `docs/build-pipeline.md` and enforced in `.github/workflows/android-soong-smoke.yml` and `.github/workflows/nashc-recovery-build.yml`.

## 4. Flashing & Installation Safety (Future Qualified Releases)

Once a device reaches qualified release status:
1. Verify the release image checksum (SHA-256) against the published release manifest.
2. Confirm your exact device codename matches the supported-device list.
3. Back up critical data off-device before modifying the recovery partition.
4. Never bypass AVB/dm-verity or bootloader warnings unless you understand the risks and have a recovery plan.
5. Check `docs/known-limitations-and-troubleshooting.md` for device-specific caveats.

## 5. Support & Maintenance

- **Architecture:** `ARCHITECTURE.md`
- **Device porting:** `docs/device-porting-standard.md`
- **Validation gates:** `docs/validation-gates.md`
- **Release process:** `docs/release-process.md`
- **Security reporting:** `SECURITY.md`
