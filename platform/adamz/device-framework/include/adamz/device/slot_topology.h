#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "adamz/device/partition_catalog.h"

namespace adamz::device {

enum class SlotScheme { kNonA, kAb, kVirtualAb, kMultiSlot };

struct DynamicPartitionGroup {
    std::string name;
    std::uint64_t maximum_size_bytes{0};
    std::vector<std::string> members;
};

struct SlotTopologyEvidence {
    std::string hardware_id;
    std::uint64_t catalog_generation{0};
    SlotScheme scheme{SlotScheme::kNonA};
    std::string active_slot;  // "a" through "d", or empty for non-A/B.
    bool virtual_ab_metadata_present{false};
    std::vector<std::string> slotted_partition_bases;
    std::vector<DynamicPartitionGroup> groups;
    std::string probe_evidence_reference;
    // Explicit bootloader slot suffixes. Empty preserves legacy two-slot A/B.
    std::vector<std::string> available_slots;
};

struct VerifiedSlotTopology {
    SlotScheme scheme{SlotScheme::kNonA};
    std::string active_slot;
    bool virtual_ab_metadata_present{false};
    std::vector<std::string> slotted_partition_bases;
    std::vector<DynamicPartitionGroup> groups;
    std::uint64_t catalog_generation{0};
    std::string verification_evidence_reference;
    std::vector<std::string> available_slots;
};

class SlotTopologyVerifier {
public:
    core::Result<VerifiedSlotTopology> Verify(
        const PartitionCatalogSnapshot& catalog,
        const SlotTopologyEvidence& evidence) const;
};

}  // namespace adamz::device
