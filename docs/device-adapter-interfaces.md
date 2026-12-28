# Device Adapter Interfaces

## 1. Design

Device adapters isolate hardware- and platform-specific behavior behind stable Adamz platform interfaces. The recovery core should depend on capability-aware interfaces, not hardcoded device paths or manufacturer-specific assumptions.

Adapters must be narrowly scoped, independently testable, and explicit about errors and unsupported operations.

## 2. Adapter families

- **Identity adapter:** reads device and board identifiers.
- **Partition adapter:** enumerates and validates physical and logical partitions.
- **Storage adapter:** mounts, unmounts, and reports filesystem capabilities.
- **Slot adapter:** reports slot state and performs only validated slot operations.
- **Boot adapter:** describes boot/recovery image capabilities and reboot targets.
- **Display adapter:** initializes display and reports supported modes.
- **Input adapter:** handles touchscreen, keys, and supported input devices.
- **USB/ADB adapter:** exposes validated transfer and debugging capabilities.
- **Encryption adapter:** reports supported encryption schemes and delegates to reviewed implementations.
- **Power adapter:** reports battery and charging state where available.

## 3. Interface contract

Each adapter should expose:
- Stable interface and version.
- Device/profile compatibility requirements.
- Capability discovery.
- Input validation.
- Operation result and structured error.
- Progress and cancellation semantics where meaningful.
- Timeout and recovery behavior.
- Logging that avoids secrets and sensitive user data.

An adapter must not silently substitute a different partition, mount target, slot, or reboot destination after a requested operation fails.

## 4. Privilege boundaries

Adapters that can alter storage, boot state, or device configuration are privileged components. Calls must be routed through the operation coordinator and security policy described in the system architecture. UI code and third-party plugins must not directly access raw block devices.

## 5. Failure behavior

- Unknown capability: report unsupported/unknown; do not guess.
- Identity mismatch: refuse device-specific destructive operations.
- Stale profile: require revalidation.
- Adapter version mismatch: disable the incompatible adapter.
- Partial operation: report exactly what completed and what failed.
- Cancellation: stop safely where possible and report if an operation cannot be interrupted.

## 6. Implementation boundary

This document defines responsibilities and behavior, not final C++/Rust interface signatures. Concrete APIs will be specified alongside the first working platform implementation and reviewed against the selected TWRP baseline.
