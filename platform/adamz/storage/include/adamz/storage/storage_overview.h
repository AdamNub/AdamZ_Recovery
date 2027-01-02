#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "adamz/storage/mount_monitor.h"

namespace adamz::storage {

// Sanitized volume summary suitable for recovery UI display.
// Opaque storage IDs and raw block device paths are intentionally omitted.
struct StorageVolumeView {
    std::string mount_id;
    std::string filesystem_type;
    MountState state{MountState::kUnknown};
    StorageHealth health{StorageHealth::kUnknown};
    std::uint64_t total_bytes{0};
    std::uint64_t available_bytes{0};
    std::uint64_t used_bytes{0};
    int used_percent{-1};  // 0..100 when total_bytes > 0, -1 when unknown.
    bool mounted{false};
    bool writable{false};
    bool low_space{false};
};

struct StorageOverviewSummary {
    std::vector<StorageVolumeView> volumes;
    std::size_t mounted_count{0};
    std::size_t writable_count{0};
    std::size_t error_count{0};
    std::uint64_t total_bytes{0};
    std::uint64_t available_bytes{0};
};

const char* MountStateToString(MountState state) noexcept;
const char* StorageHealthToString(StorageHealth health) noexcept;

// Builds a sanitized, sorted overview of all observed mounts from MountStateMonitor.
// Does not mount/unmount volumes, probe hardware, or grant write access.
class StorageOverviewPresenter final {
public:
    explicit StorageOverviewPresenter(const MountStateMonitor& monitor,
                                      int low_space_threshold_percent = 10);

    StorageOverviewSummary Build() const;

private:
    const MountStateMonitor& monitor_;
    int low_space_threshold_percent_;
};

}  // namespace adamz::storage
