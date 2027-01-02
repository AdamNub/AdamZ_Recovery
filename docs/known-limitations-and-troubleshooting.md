# Known Limitations & Troubleshooting

## 1. Known Limitations

### Platform & Device Compatibility
- Host CI compilation and unit tests **do not** prove compatibility with any physical Android device.
- Currently tracked reference device (`nashc` / Realme 8) remains **experimental** until full on-device boot, touch, storage, and power-loss qualification pass.
- Core modules are device-independent; device-specific capabilities must come through validated adapters and signed device profile bundles.

### Deferred / Disabled Capabilities
- **File restore & partition restore:** Intentionally fail-closed behind explicit enablement policies pending durable journal, mount-identity, and power-loss qualification.
- **Backup encryption:** Not yet implemented or enabled; requires separate cryptographic design review.
- **Production ROM diagnostics:** Host-tested and compile-declared; on-device SELinux, init `.rc`, and install-ID provisioning remain subject to full ROM integration testing.
- **Native TWRP XML controls:** Several newer foundation modules expose C++ APIs and presenters awaiting full native TWRP XML page wiring.

### Environment Constraints
- **Android/Termux hosts:**
  - `/tmp` is not writable — use `$TMPDIR`.
  - SELinux may deny `linkat()` (hard links) inside app data directories, causing `SafeCopyFileAt` / `PosixRomDiagnosticSpool` publication tests to fail closed.
  - Default API level 24 lacks `getrandom()`; `adamz-rom-diagnostics` falls back to `/dev/urandom` on API < 28 (Android 12.1 Soong uses `getrandom()` directly).
- **Physical power-loss:** Userspace `fork()`/`SIGKILL` tests cannot certify flash translation layer (FTL/eMMC/UFS) durability.

## 2. Compatibility Matrix (Summary)

| Target | Build Status | On-Device Status | Notes |
|---|---|---|---|
| Linux x86_64 host (Ubuntu 24.04) | Supported & CI-tested | N/A | Primary CMake/CTest validation target. |
| Android/Termux (arm64) | Partial (no Soong/cmake by default) | Limited (`linkat` SELinux) | Suitable for source validation and targeted C++17 tests. |
| AOSP 12.1 Soong (`aosp_x86_64-eng`) | Smoke workflow configured | N/A | Verifies `libadamz_core`, `libadamz_twrp_ui`, `libguitwrp`, daemon, and tests compile. |
| Realme 8 (`nashc`) | Manual workflow only | **Experimental / Unqualified** | Requires hardware validation and release-gate signoff. |

## 3. Troubleshooting

| Symptom | Likely Cause | Resolution |
|---|---|---|
| `CMake tests without Soong test modules` | Test added to `CMakeLists.txt` without matching `cc_test` in `Android.bp` | Add matching `cc_test` in the appropriate `platform/adamz/**/Android.bp` and re-run `python3 scripts/validate-adamz-tree.py`. |
| `libadamz_core omits CMake sources` | Source list drift between CMake and Soong | Align `platform/adamz/core/CMakeLists.txt` and `platform/adamz/Android.bp`. |
| `linkat()` returns `EACCES` / `EPERM` on Android/Termux | App sandbox SELinux blocks hard links | Run full `linkat`-dependent tests on Ubuntu Linux CI or a qualified target environment. |
| `mkdtemp("/tmp/...")` fails | `/tmp` is non-writable (Termux/Android) | Honor `TMPDIR` env var before falling back to `/tmp`. |
| `use of undeclared identifier 'getrandom'` | Older tree before the `adamz/core/posix_csprng.h` fallback | Update to the current tree; API < 28 now uses `/dev/urandom`, or build with Android 12.1 Soong (`aosp_x86_64-eng`). |
| `fdopendir()` returns empty on second scan | Reused `dup()` fd shares EOF directory offset | Use `openat(dirfd, ".", O_RDONLY \| O_DIRECTORY \| O_CLOEXEC \| O_NOFOLLOW)` or call `rewinddir()`. |
| `unbound variable` in Android `envsetup.sh` | Shell `set -u` (`nounset`) enabled | Use `set +u` when sourcing `build/envsetup.sh`, running `lunch`, or calling `m`. |
| `disk space < 60 GiB` in Soong/image CI | Insufficient storage for pinned 47+ GiB checkout | Free storage or use a larger runner. Never bypass the safety threshold. |
