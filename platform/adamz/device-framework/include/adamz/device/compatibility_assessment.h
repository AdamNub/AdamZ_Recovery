#pragma once

#include <string>
#include <vector>

#include "adamz/device/verified_device_discovery.h"

namespace adamz::device {

enum class CapabilityReadiness {
    kReadyReadOnly,
    kUnsupported,
    kUnknown,
    kBlocked,
};

struct CapabilityAssessment {
    std::string capability_id;
    CapabilityReadiness readiness{CapabilityReadiness::kUnknown};
    std::string reason;
    std::string evidence_reference;
};

struct DeviceCompatibilityAssessment {
    std::string hardware_id;
    std::uint64_t catalog_generation{0};
    bool identity_verified{false};
    std::vector<CapabilityAssessment> capabilities;
    std::vector<std::string> blockers;
    bool destructive_operations_permitted{false};
};

// Pure assessment over one already-verified discovery snapshot. This is
// informational readiness only; it never authorizes operations.
class DeviceCompatibilityAssessor final {
public:
    core::Result<DeviceCompatibilityAssessment> Assess(
        const VerifiedDeviceDiscovery& discovery) const;
};

}  // namespace adamz::device
