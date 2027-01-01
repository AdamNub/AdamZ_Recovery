#pragma once

#include <optional>
#include <string>

#include "adamz/ui/hardware_info.h"

namespace adamz::ui {

struct HardwareProbePaths {
    std::string power_supply_dir{"/sys/class/power_supply"};
    std::string meminfo_path{"/proc/meminfo"};
    std::string storage_path{"/data"};
};

// Read-only Linux/POSIX sensor readers for HardwareInfoPresenter.
// Uses bounded, no-follow regular-file reads and fails closed to std::nullopt
// whenever sysfs/procfs entries are absent, unreadable, or malformed.
// Never invents sensor values.
std::optional<BatterySnapshot> ReadLinuxBatterySnapshot(
    const std::string& power_supply_dir = "/sys/class/power_supply");

std::optional<MemorySnapshot> ReadLinuxMemorySnapshot(
    const std::string& meminfo_path = "/proc/meminfo");

std::optional<StorageSummarySnapshot> ReadPosixStorageSummary(
    const std::string& mount_path);

}  // namespace adamz::ui
