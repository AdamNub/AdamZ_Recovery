#include "adamz/device/live_linux_device_discovery.h"

#include <utility>

namespace adamz::device {

LiveLinuxDeviceDiscovery::LiveLinuxDeviceDiscovery(
    IVerifiedDeviceIdentitySource& identity,
    ISlotTopologyEvidenceSource& topology,
    IBootControlMetadataSource* boot_control,
    std::string sys_block_root)
    : inventory_(sys_block_root),
      partition_provider_(inventory_, identity),
      partition_service_(partition_provider_, catalog_),
      mapping_probe_(std::move(sys_block_root)),
      discovery_(partition_service_, mapping_probe_, topology, boot_control) {}

core::Result<VerifiedDeviceDiscovery> LiveLinuxDeviceDiscovery::Discover() {
    // VerifiedDeviceDiscoveryService refreshes the partition catalog, reads
    // current mappings, verifies topology and checks the catalog generation
    // again before returning. No previous snapshot is treated as current.
    return discovery_.Discover();
}

}  // namespace adamz::device
