#pragma once

#include "adamz/core/operation_coordinator.h"
#include "adamz/device/compatibility_assessment.h"

namespace adamz::device {

// Production wiring adapter: each Check performs a new discovery and a new
// compatibility assessment. The current platform intentionally permits only
// explicitly assessed read-only capabilities.
class DeviceCompatibilityOperationGate final
    : public core::IOperationReadinessGate {
public:
    explicit DeviceCompatibilityOperationGate(
        VerifiedDeviceDiscoveryService& discovery)
        : discovery_(discovery) {}

    core::OperationReadiness Check(
        const core::OperationRequest& request) override;

private:
    VerifiedDeviceDiscoveryService& discovery_;
    DeviceCompatibilityAssessor assessor_;
};

}  // namespace adamz::device
