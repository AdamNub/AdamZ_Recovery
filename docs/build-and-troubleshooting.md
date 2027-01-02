# Build Instructions & Troubleshooting Guide

This guide covers building, validating, and verifying Adamz Recovery outputs for both host CMake/CTest development and Android/TWRP Soong workspaces.

## 1. Quick start

### Check your environment

```bash
# Host CMake/CTest build check
bash scripts/check-build-env.sh --mode host

# Full Android/TWRP recovery workspace check (Linux x86_64 recommended)
bash scripts/check-build-env.sh --mode android --dir "$HOME/AdamzRecovery-source"
```

The checker never installs packages automatically. Missing tools are reported with exact `[MISSING]` lines and install hints.

### Build and test on host (CMake + CTest)

```bash
bash scripts/build-platform.sh --mode host --build-type Debug --werror
```

What it does:
1. Runs `scripts/check-build-env.sh --mode host`.
2. Runs `scripts/validate-adamz-tree.py` (manifest + CMake/Soong source parity).
3. Configures CMake from the root `CMakeLists.txt` (compatible with both root and `platform/adamz/core`).
4. Builds `libadamz_core.a` and all host test binaries.
5. Runs `ctest --output-on-failure`.
6. Verifies all expected artifacts and writes `build/adamz-host/adamz-artifacts.sha256`.

Preview commands without building:

```bash
bash scripts/build-platform.sh --mode host --dry-run
```

### Validate build files and manifests only

```bash
bash scripts/build-platform.sh --mode validate
```

### Build Android Soong modules in a staged workspace

```bash
bash scripts/build-platform.sh --mode android-modules --android-top "$HOME/AdamzRecovery-source"
```

This discovers all `Android.bp` files under `platform/adamz` (including `device-framework/Android.bp` and `storage/Android.bp`) via `scripts/list-soong-modules.py`, disables shell `nounset` while running Android's `build/envsetup.sh` and `m`, explicitly builds `libadamz_core`, `libadamz_rom_diagnostics_core`, `libadamz_twrp_ui`, `libguitwrp`, the `adamz-rom-diagnostics` daemon, and every discovered `cc_test` module, records phase logs and a failure summary, and verifies every expected artifact in `out/soong/.intermediates`.

List discovered Soong modules directly:

```bash
python3 scripts/list-soong-modules.py --root platform/adamz --format summary
```

## 2. Artifact validation

```bash
# Host CMake outputs
bash scripts/verify-build-artifacts.sh --mode host \
  --build-dir build/adamz-host --manifest build/adamz-host/adamz-artifacts.sha256

# Android Soong intermediates
bash scripts/verify-build-artifacts.sh --mode android-soong \
  --out-dir "$HOME/AdamzRecovery-source/out/soong/.intermediates"

# Recovery boot image (checks non-empty, ANDROID! magic, size limit, SHA-256)
bash scripts/verify-build-artifacts.sh --mode android-image \
  --image out/target/product/nashc/recovery.img \
  --max-bytes 134217728 \
  --manifest recovery.img.sha256
```

## 3. Running in Termux (Android phone)

Full bootable recovery images cannot be built on Termux (requires a 47+ GiB pinned Android/TWRP checkout, Soong, and Linux x86_64 host tooling). In Termux you can still:
- Run `python3 scripts/validate-adamz-tree.py`.
- Run `bash scripts/test-build-scripts.sh`.
- Compile and run individual C++17 test suites directly with `g++` or `clang++` (`-std=c++17 -Wall -Wextra -Werror`).
- Run full CMake/CTest and Soong smoke validation on GitHub Actions (`source-validation.yml` and `android-soong-smoke.yml`).

## 4. Troubleshooting

| Symptom | Cause | Fix |
|---|---|---|
| `[MISSING] cmake` / `repo` / `g++` | Required build tool not installed | Install using the printed `apt-get` or `pkg` hint and re-run `check-build-env.sh`. |
| `libadamz_core omits CMake sources` | `.cpp` added to `CMakeLists.txt` but missing in `platform/adamz/Android.bp` (or vice versa) | Add the source and its matching `cc_test` module to both files, then re-run `python3 scripts/validate-adamz-tree.py`. |
| `CMake tests without Soong test modules` | Host test added in `CMakeLists.txt` without a `cc_test` in `Android.bp` | Add the corresponding `cc_test` block in `platform/adamz/Android.bp`. |
| `unbound variable` when sourcing `build/envsetup.sh` | Shell `set -u` (`nounset`) enabled | Use `scripts/build-platform.sh --mode android-modules`, which wraps `envsetup.sh` with `set +u`. |
| `disk space ... < 60 GiB` | Insufficient free storage for full Android/TWRP checkout | Free disk space or use a larger build runner. Do not bypass the safety floor. |
| `Recovery image missing ANDROID! boot header magic` | Corrupted, truncated, or wrong output file passed to `--image` | Check the exact `recoveryimage` build log and confirm you passed `out/target/product/<device>/recovery.img`. |
| `Recovery image exceeds max limit` | Image grew larger than target partition size (128 MiB default) | Inspect ramdisk/kernel size or pass the verified device partition limit via `--max-bytes`. |
| Duplicate `link()` or symbol shadowing compiler error | Local variable shadows POSIX function name | Qualify global POSIX calls (e.g. `::link(...)`) or rename the local variable. |
| `fdopendir()` returns empty on second scan | Reused dup'd directory fd shares cursor offset at EOF | Call `rewinddir()` after `fdopendir()`, or open an independent directory fd via `openat(dirfd, ".", ...)`. |
| `mkdtemp("/tmp/...")` fails on Termux | `/tmp` is not writable on Android/Termux | Use `std::getenv("TMPDIR")` with `/tmp` fallback in tests and scripts. |
