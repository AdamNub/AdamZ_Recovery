#pragma once

#include <optional>
#include <vector>

#include "adamz/device/boot_control_metadata.h"
#include "adamz/device/partition_discovery.h"
#include "adamz/device/current_catalog_block_device_resolver.h"
#include "adamz/device/slot_topology.h"

namespace adamz::device {

class ISlotTopologyEvidenceSource {
public:
    virtual ~ISlotTopologyEvidenceSource() = default;
    virtual core::Result<SlotTopologyEvidence> DiscoverTopology(
        const PartitionCatalogSnapshot& catalog) = 0;
};

struct VerifiedDeviceDiscovery {
    PartitionCatalogSnapshot catalog;
    std::vector<VerifiedPartitionMapping> mappings;
    VerifiedSlotTopology topology;
    // Present only when a verified A/B-like topology has matching, parsed
    // boot-control metadata. Non-A/B devices legitimately leave it empty.
    std::optional<VerifiedBootControlMetadata> boot_control;
};

class VerifiedDeviceDiscoveryService final {
public:
    VerifiedDeviceDiscoveryService(
        PartitionDiscoveryService& partitions,
        IPartitionMappingEvidenceSource& mappings,
        ISlotTopologyEvidenceSource& topology,
        IBootControlMetadataSource* boot_control_source = nullptr)
        : partitions_(partitions), mappings_(mappings), topology_(topology),
          boot_control_source_(boot_control_source) {}

    core::Result<VerifiedDeviceDiscovery> Discover();

private:
    PartitionDiscoveryService& partitions_;
    IPartitionMappingEvidenceSource& mappings_;
    ISlotTopologyEvidenceSource& topology_;
    IBootControlMetadataSource* boot_control_source_;
    PartitionMappingVerifier mapping_verifier_;
    SlotTopologyVerifier topology_verifier_;
    BootControlMetadataDiscovery boot_control_discovery_;
};

}  // namespace adamz::device
