#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "adamz/device/compatibility_assessment.h"

namespace adamz::device {

// Sanitized partition information intended for the recovery UI and diagnostics.
// Opaque mapping references and kernel block-device paths are deliberately omitted.
struct InspectedPartition {
    std::string logical_name;
    std::uint64_t size_bytes{0};
    std::string filesystem;
    bool mountable{false};
    bool writable{false};
};

struct DeviceInspectionReport {
    std::string manufacturer;
    std::string product;
    std::string codename;
    std::string hardware_id;
    bool identity_verified{false};
    std::uint64_t catalog_generation{0};
    SlotScheme slot_scheme{SlotScheme::kNonA};
    std::string active_slot;
    std::vector<std::string> available_slots;
    std::vector<InspectedPartition> partitions;
    DeviceCompatibilityAssessment compatibility;
};

// Read-only inspection facade. It refreshes and verifies live discovery for each
// request, then publishes a sanitized report. It has no write/mount/flash API.
class DeviceInspectionService final {
public:
    explicit DeviceInspectionService(VerifiedDeviceDiscoveryService& discovery)
        : discovery_(discovery) {}

    core::Result<DeviceInspectionReport> Inspect();

private:
    VerifiedDeviceDiscoveryService& discovery_;
    DeviceCompatibilityAssessor assessor_;
};

}  // namespace adamz::device
