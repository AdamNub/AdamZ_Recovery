#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "adamz/device/verified_device_discovery.h"

namespace adamz::device {

struct ManagedPartition {
    std::string logical_name;
    std::uint64_t size_bytes{0};
    std::string filesystem;
    bool mountable{false};
    bool writable{false};
    bool mapping_verified{false};
};

struct PartitionManagementSnapshot {
    std::string hardware_id;
    std::uint64_t catalog_generation{0};
    SlotScheme slot_scheme{SlotScheme::kNonA};
    std::string active_slot;
    std::vector<std::string> available_slots;
    std::vector<std::string> slotted_partition_bases;
    std::vector<ManagedPartition> partitions;
};

// A resolved target is still only a reference to verified metadata. It is not
// a write permit and cannot be used to bypass PartitionSafetyGuard.
struct ResolvedPartitionTarget {
    std::string hardware_id;
    std::string logical_name;
    std::optional<std::string> slot;
    std::uint64_t size_bytes{0};
    std::uint64_t catalog_generation{0};
    std::string opaque_target_reference;
    std::string mapping_evidence_reference;
};

class PartitionSlotManager final {
public:
    explicit PartitionSlotManager(VerifiedDeviceDiscoveryService& discovery)
        : discovery_(discovery) {}

    core::Result<PartitionManagementSnapshot> Inspect();
    core::Result<ResolvedPartitionTarget> ResolveTarget(
        const std::string& partition_or_base,
        const std::optional<std::string>& slot = std::nullopt);

private:
    VerifiedDeviceDiscoveryService& discovery_;
};

}  // namespace adamz::device
