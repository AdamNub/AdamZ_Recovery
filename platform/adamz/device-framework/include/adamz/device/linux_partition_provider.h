#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "adamz/device/partition_discovery.h"

namespace adamz::device {

// Normalized, read-only facts collected from Linux sysfs. The inventory adapter
// must not open /dev nodes or infer that a partition is safe to modify.
struct LinuxSysfsPartition {
    std::string kernel_name;
    std::string partition_name;  // uevent PARTNAME; empty means not addressable logically.
    std::uint64_t size_512_byte_sectors{0};  // sysfs "size" unit.
    bool read_only{true};                  // sysfs "ro" attribute.
    std::string evidence_reference;
};

struct LinuxSysfsInventory {
    std::vector<LinuxSysfsPartition> partitions;
    std::string snapshot_evidence_reference;
};

class ILinuxSysfsInventorySource {
public:
    virtual ~ILinuxSysfsInventorySource() = default;
    virtual core::Result<LinuxSysfsInventory> ReadPartitionInventory() = 0;
};

// Identity must come from an independent, reviewed source (for example,
// bootloader/device-tree identity validation), never from a sysfs directory name.
class IVerifiedDeviceIdentitySource {
public:
    virtual ~IVerifiedDeviceIdentitySource() = default;
    virtual core::Result<recovery::DeviceIdentity> QueryVerifiedIdentity() = 0;
};

// Converts Linux inventory facts into the common catalog format. It deliberately
// marks all discovered partitions non-mountable and non-writable: sysfs alone
// does not establish filesystem type, mount safety, or authorization.
class LinuxPartitionDiscoveryProvider final : public IPartitionDiscoveryProvider {
public:
    LinuxPartitionDiscoveryProvider(ILinuxSysfsInventorySource& inventory,
                                    IVerifiedDeviceIdentitySource& identity)
        : inventory_(inventory), identity_(identity) {}

    core::Result<PartitionDiscoveryEvidence> Discover() override;

private:
    ILinuxSysfsInventorySource& inventory_;
    IVerifiedDeviceIdentitySource& identity_;
};

}  // namespace adamz::device
