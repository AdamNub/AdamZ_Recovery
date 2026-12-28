# Adamz Core — Foundation 0.1

This directory contains the first device-independent C++ foundation for Adamz Recovery.

## Implemented in this baseline

- Shared capability, operation, error, and result types.
- Thread-safe capability registry.
- Capability status distinction: tested, untested, unsupported, unknown.
- Operation lifecycle state machine with explicit legal transitions.
- Standalone CMake build and unit tests.

## Deliberately not implemented yet

This foundation does not perform recovery operations, access partitions, authorize destructive actions, persist operation journals, load modules, or communicate with TWRP. Those responsibilities belong to later reviewed components and the Recovery Bridge.

## Build and test

```sh
cmake -S . -B build -DADAMZ_BUILD_TESTS=ON
cmake --build build --parallel
ctest --test-dir build --output-on-failure
```

Requires CMake 3.16+ and a C++17 compiler.

## Safety

This is a host-testable platform foundation only. It is not a recovery image and must not be used to perform device writes.
