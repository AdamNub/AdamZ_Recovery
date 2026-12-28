#pragma once

#include <string>
#include <utility>

#include "adamz/device/linux_partition_provider.h"

namespace adamz::device {

// POSIX read-only reader for Linux /sys/block. It reads sysfs attributes only;
// it never opens /dev nodes. The root is injectable for isolated fixture tests.
class PosixLinuxSysfsInventorySource final : public ILinuxSysfsInventorySource {
public:
    explicit PosixLinuxSysfsInventorySource(std::string sys_block_root = "/sys/block")
        : sys_block_root_(std::move(sys_block_root)) {}

    core::Result<LinuxSysfsInventory> ReadPartitionInventory() override;

private:
    std::string sys_block_root_;
};

}  // namespace adamz::device
