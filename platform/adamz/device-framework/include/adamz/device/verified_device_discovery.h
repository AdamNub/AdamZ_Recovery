#pragma once

#include <string>
#include <vector>

#include "adamz/device/partition_discovery.h"
#include "adamz/device/current_catalog_block_device_resolver.h"
#include "adamz/device/slot_topology.h"

namespace adamz::device {

// Supplies raw topology observations for one exact catalog generation.
// The source is not trusted merely because it implements this interface;
// SlotTopologyVerifier independently checks its claims against the catalog.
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
};

// Coordinates read-only identity/partition discovery, live block mapping,
// and slot-topology validation into one generation-bound result. Any stage
// failure returns no session result; callers must not reuse an older result
// as if it described the current device.
class VerifiedDeviceDiscoveryService final {
public:
    VerifiedDeviceDiscoveryService(
        PartitionDiscoveryService& partitions,
        IPartitionMappingEvidenceSource& mappings,
        ISlotTopologyEvidenceSource& topology)
        : partitions_(partitions), mappings_(mappings), topology_(topology) {}

    core::Result<VerifiedDeviceDiscovery> Discover();

private:
    PartitionDiscoveryService& partitions_;
    IPartitionMappingEvidenceSource& mappings_;
    ISlotTopologyEvidenceSource& topology_;
    PartitionMappingVerifier mapping_verifier_;
    SlotTopologyVerifier topology_verifier_;
};

}  // namespace adamz::device
