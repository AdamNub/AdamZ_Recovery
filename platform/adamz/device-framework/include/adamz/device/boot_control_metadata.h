#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "adamz/device/slot_topology.h"
#include "adamz/device/partition_mapping.h"

namespace adamz::device {

constexpr std::size_t kBootloaderControlV1Size = 32;

struct BootControlSlotMetadata {
    std::uint8_t priority{0};
    std::uint8_t tries_remaining{0};
    bool successful_boot{false};
    bool verity_corrupted{false};
};

struct ParsedBootControlMetadata {
    std::string active_slot;
    std::uint8_t version{0};
    std::uint8_t slot_count{0};
    std::uint8_t recovery_tries_remaining{0};
    std::vector<BootControlSlotMetadata> slots;
    std::uint32_t stored_crc32{0};
};

struct BootControlMetadataEvidence {
    std::string hardware_id;
    std::uint64_t catalog_generation{0};
    std::string source_partition;
    std::uint64_t byte_offset{0};
    std::vector<std::uint8_t> bytes;
    std::string evidence_reference;
};

struct VerifiedBootControlMetadata {
    ParsedBootControlMetadata metadata;
    std::string hardware_id;
    std::uint64_t catalog_generation{0};
    std::string source_partition;
    std::uint64_t byte_offset{0};
    std::string evidence_reference;
};

core::Result<ParsedBootControlMetadata> ParseBootloaderControlV1(
    const std::vector<std::uint8_t>& bytes);

class IBootControlMetadataSource {
public:
    virtual ~IBootControlMetadataSource() = default;
    virtual core::Result<BootControlMetadataEvidence> ReadBootControlMetadata(
        const PartitionCatalogSnapshot& catalog,
        const std::vector<VerifiedPartitionMapping>& mappings) = 0;
};

// Read-only parser and consistency gate. The source adapter must independently
// establish the correct metadata region; this class never opens a block device.
class BootControlMetadataDiscovery final {
public:
    core::Result<VerifiedBootControlMetadata> Discover(
        const PartitionCatalogSnapshot& catalog,
        const VerifiedSlotTopology& topology,
        const std::vector<VerifiedPartitionMapping>& mappings,
        IBootControlMetadataSource& source) const;
};

}  // namespace adamz::device
