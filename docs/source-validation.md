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

GitHub Actions runs the same manifest/source checks and complete host CTest suite on
pushes to `main`, pull requests, and manual dispatch. The clean host build and all 32 CTest tests passed in [CI run 52308641232](https://github.com/AdamNub/AdamZ_Recovery/actions/runs/52308641232). This workflow does not build a
full Android recovery image and does not certify hardware behavior. The nashc manifest
is intentionally marked bootstrap-only and is not a release manifest.
