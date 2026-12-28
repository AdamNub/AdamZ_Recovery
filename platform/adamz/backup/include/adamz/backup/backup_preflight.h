#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "adamz/backup/backup.h"
#include "adamz/recovery/bridge.h"

namespace adamz::backup {

struct BackupDeviceSnapshot {
    recovery::DeviceIdentity identity;
    std::uint64_t catalog_generation{0};
    std::vector<recovery::PartitionInfo> partitions;
};

struct BackupPreflightResult {
    std::string hardware_id;
    std::uint64_t catalog_generation{0};
    std::vector<std::string> selected_partitions;
    std::uint64_t expected_bytes{0};
    bool encryption_requested{false};
};

struct RestorePreflightResult {
    std::string hardware_id;
    std::uint64_t catalog_generation{0};
    std::vector<std::string> selected_partitions;
    std::uint64_t expected_bytes{0};
    bool integrity_verified{false};
};

// Validates backup/restore metadata only. It never reads or writes partition
// data, creates backup files, consumes authorization, or issues restore I/O.
class BackupPreflightValidator {
public:
    core::Result<BackupPreflightResult> ValidateCreate(
        const BackupDeviceSnapshot& device,
        const BackupPlan& plan) const;

    core::Result<RestorePreflightResult> ValidateRestore(
        const BackupDeviceSnapshot& device,
        const BackupManifest& manifest,
        const std::vector<std::string>& selected_partitions,
        bool integrity_verified) const;
};

}  // namespace adamz::backup
