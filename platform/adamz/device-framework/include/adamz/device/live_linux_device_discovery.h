#pragma once

#include <string>
#include <utility>

#include "adamz/device/linux_block_mapping_probe.h"
#include "adamz/device/linux_sysfs_reader.h"
#include "adamz/device/verified_device_discovery.h"

namespace adamz::device {

// Owns the live Linux discovery pipeline used by recovery. Identity and slot
// evidence remain injected because they must be backed by authenticated
// platform/profile sources; partition inventory and mapping are read directly
// from the current kernel sysfs view on every Discover() call.
class LiveLinuxDeviceDiscovery final {
public:
    LiveLinuxDeviceDiscovery(
        IVerifiedDeviceIdentitySource& identity,
        ISlotTopologyEvidenceSource& topology,
        IBootControlMetadataSource* boot_control = nullptr,
        std::string sys_block_root = "/sys/block");

    core::Result<VerifiedDeviceDiscovery> Discover();

    PartitionCatalog& catalog() { return catalog_; }
    const PartitionCatalog& catalog() const { return catalog_; }
    PosixLinuxBlockMappingProbe& mapping_probe() { return mapping_probe_; }

private:
    PosixLinuxSysfsInventorySource inventory_;
    LinuxPartitionDiscoveryProvider partition_provider_;
    PartitionCatalog catalog_;
    PartitionDiscoveryService partition_service_;
    PosixLinuxBlockMappingProbe mapping_probe_;
    VerifiedDeviceDiscoveryService discovery_;
};

}  // namespace adamz::device
