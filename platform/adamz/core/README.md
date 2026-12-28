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

## Operation Coordinator

The initial `OperationCoordinator` is the policy-gated orchestration path from a caller request to the Recovery Bridge. It requires a registered capability marked `kSupportedTested`, verified device identity, complete passing preflight evidence, a policy allow decision, and (for high/critical risk) a matching unexpired single-use authorization grant.

The coordinator returns in `kRunning` after bridge acceptance. It does not claim completion; a future monitor must consume bridge progress and perform verification before the operation can become successful.

The host integration test uses a synthetic `MockRecoveryBridge` that performs no device I/O. It is not a substitute for device integration tests.

### Remaining limitations

Capability registration and trusted identity evidence still need secure providers. Authorization is in-memory. Concrete bridge implementations, progress monitoring, durable audit, robust cancellation semantics and hardware validation remain pending. This is an orchestration baseline, not a production destructive-operation engine.

## Operation Monitor

The initial `OperationMonitor` polls the Recovery Bridge and validates that progress belongs to the requested operation, has a non-empty phase, has a non-zero total, and does not exceed its total.

- In-progress updates leave the operation running.
- A bridge success report moves the state to verifying; `VerifyOperation` must also pass before success is recorded.
- Failure, cancellation, partial completion and recovery-required outcomes map to explicit terminal states.
- Cancellation is only requested through the bridge. It is never treated as complete until a later progress poll reports a terminal cancellation outcome.
- Progress percentage is calculated without integer multiplication overflow.

The bridge contract now exposes terminal outcomes, cancellation requests and operation verification. The mock integration tests cover progress, verified completion and the distinction between requesting cancellation and observing cancellation.

This monitor is synchronous and caller-driven: a future service/UI loop must schedule polling, persist audit events and handle process restarts. No concrete device bridge or hardware behavior exists yet.

## Operation Journal

The initial `OperationJournal` is a thread-safe append-only in-memory event store. It assigns global sequence numbers, validates required fields and bounded summary/diagnostic sizes, rejects per-operation timestamp rollback, supports per-operation history and full-history reads, and checks contiguous sequence numbering.

A separate CTest executable covers append ordering, per-operation reads, invalid events, timestamp rollback and sequence integrity.

This is not durable audit storage: events disappear when the process exits. The sequence check is not cryptographic tamper detection. Production persistence, atomic writes/fsync, authenticated integrity, rotation, privacy-safe export and crash recovery remain future work.
