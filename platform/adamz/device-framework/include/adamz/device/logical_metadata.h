#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "adamz/device/partition_catalog.h"

namespace adamz::device {

// Normalized, decoded representation supplied by a future liblp-compatible
// parser adapter. This layer validates structure; it does not parse raw bytes.
struct LogicalMetadataGeometry {
    std::uint64_t metadata_max_size{0};
    std::uint32_t slot_count{0};
    std::uint32_t logical_block_size{0};
    std::uint64_t primary_copy_offset{0};
    std::uint64_t backup_copy_offset{0};
};

struct LogicalMetadataBlockDevice {
    std::string name;
    std::uint64_t size_bytes{0};
    std::uint64_t first_logical_sector{0};
};

struct LogicalMetadataExtent {
    std::uint64_t logical_sector{0};
    std::uint64_t sector_count{0};
    std::string block_device_name;
    std::uint64_t physical_sector{0};
};

struct LogicalMetadataPartition {
    std::string name;
    std::string group_name;
    std::uint32_t attributes{0};
    std::vector<LogicalMetadataExtent> extents;
};

struct LogicalMetadataGroup {
    std::string name;
    std::uint64_t maximum_size_bytes{0};
};

struct LogicalMetadataModel {
    std::string hardware_id;
    std::uint64_t catalog_generation{0};
    std::uint32_t metadata_slot{0};
    LogicalMetadataGeometry geometry;
    std::vector<LogicalMetadataBlockDevice> block_devices;
    std::vector<LogicalMetadataGroup> groups;
    std::vector<LogicalMetadataPartition> partitions;
    std::string source_evidence_reference;
};

struct VerifiedLogicalMetadata {
    std::uint64_t catalog_generation{0};
    std::uint32_t metadata_slot{0};
    std::vector<LogicalMetadataBlockDevice> block_devices;
    std::vector<LogicalMetadataGroup> groups;
    std::vector<LogicalMetadataPartition> partitions;
    std::string verification_evidence_reference;
};

class LogicalMetadataValidator {
public:
    core::Result<VerifiedLogicalMetadata> Validate(
        const PartitionCatalogSnapshot& catalog,
        const LogicalMetadataModel& model) const;
};

}  // namespace adamz::device
