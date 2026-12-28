#include "adamz/device/partition_discovery.h"

namespace adamz::device {

core::Result<PartitionCatalogSnapshot> PartitionDiscoveryService::Refresh() {
    auto evidence = provider_.Discover();
    if (!evidence.ok()) {
        return core::Result<PartitionCatalogSnapshot>::Failure(evidence.error());
    }

    auto replaced = catalog_.Replace(
        evidence.value().identity,
        evidence.value().partitions,
        evidence.value().snapshot_evidence_reference);
    if (!replaced.ok()) {
        return core::Result<PartitionCatalogSnapshot>::Failure(replaced.error());
    }
    return catalog_.Snapshot();
}

core::Result<PartitionCatalogSnapshot> PartitionDiscoveryService::Snapshot() const {
    return catalog_.Snapshot();
}

}  // namespace adamz::device
