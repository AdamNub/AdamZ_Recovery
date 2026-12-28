#pragma once

#include <string>
#include <vector>

#include "adamz/device/partition_catalog.h"

namespace adamz::device {

// Raw discovery is provider-supplied evidence, not an authorization grant.
// Implementations must obtain identity and partition data from the live device.
struct PartitionDiscoveryEvidence {
    recovery::DeviceIdentity identity;
    std::vector<recovery::PartitionInfo> partitions;
    std::string snapshot_evidence_reference;
};

class IPartitionDiscoveryProvider {
public:
    virtual ~IPartitionDiscoveryProvider() = default;
    virtual core::Result<PartitionDiscoveryEvidence> Discover() = 0;
};

class PartitionDiscoveryService {
public:
    explicit PartitionDiscoveryService(IPartitionDiscoveryProvider& provider,
                                       PartitionCatalog& catalog)
        : provider_(provider), catalog_(catalog) {}

    // Replaces the catalog only after the provider returns a complete snapshot
    // accepted by PartitionCatalog. The returned snapshot is the committed view.
    core::Result<PartitionCatalogSnapshot> Refresh();
    core::Result<PartitionCatalogSnapshot> Snapshot() const;

private:
    IPartitionDiscoveryProvider& provider_;
    PartitionCatalog& catalog_;
};

}  // namespace adamz::device
