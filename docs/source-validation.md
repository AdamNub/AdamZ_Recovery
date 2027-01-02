# Source validation and CI

The repository uses one canonical Android Soong library, `libadamz_core`, declared in
`platform/adamz/Android.bp`. Device-framework test modules depend on that library;
the device-framework directory must not redeclare it.

The host build remains defined by `platform/adamz/core/CMakeLists.txt`. The source
validator checks that all CMake and Soong source references exist, that CMake and Soong library sources and test sources are aligned, that Soong module names are unique, and that the nashc bootstrap manifest agrees with its JSON source lock and pinned remote commits.

Run locally:

```bash
python3 scripts/validate-adamz-tree.py
cmake -S platform/adamz/core -B build/adamz-host -DADAMZ_BUILD_TESTS=ON
cmake --build build/adamz-host --parallel 2
ctest --test-dir build/adamz-host --output-on-failure --parallel 2
```

To additionally fetch each pinned project commit from its declared GitHub owner:

```bash
python3 scripts/validate-adamz-tree.py --verify-remote-revisions
```

GitHub Actions runs the host build and complete CTest suite first. Source validation is triggered only after successful host CI, and Android Soong smoke compilation is triggered only after successful source validation. Host CI currently reports 118 tests. Android Soong smoke requires an executable artifact for every declared Adamz Android test module, but does not execute those Android test binaries. The three workflows support manual dispatch for final integrated verification; run them in parallel on the remediation branch after all staged fixes and cleanup, then merge the validated branch to `main`. The automatic Host CI → Source Validation → Soong chain follows successful Host CI runs on all branches except the dedicated `audit-remediation` branch, which is reserved for manual parallel final verification. This workflow does not build a
full Android recovery image and does not certify hardware behavior. The nashc manifest
is intentionally marked bootstrap-only and is not a release manifest.
