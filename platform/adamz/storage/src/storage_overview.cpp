#include "adamz/storage/storage_overview.h"

#include <algorithm>
#include <limits>
#include <utility>

namespace adamz::storage {
namespace {
std::uint64_t SaturatingAdd(std::uint64_t a, std::uint64_t b) {
    return b > std::numeric_limits<std::uint64_t>::max() - a
               ? std::numeric_limits<std::uint64_t>::max() : a + b;
}
}  // namespace

const char* MountStateToString(MountState state) noexcept {
    switch (state) {
        case MountState::kUnknown: return "unknown";
        case MountState::kUnmounted: return "unmounted";
        case MountState::kMountedReadOnly: return "mounted_ro";
        case MountState::kMountedReadWrite: return "mounted_rw";
        case MountState::kBusy: return "busy";
        case MountState::kError: return "error";
    }
    return "unknown";
}

const char* StorageHealthToString(StorageHealth health) noexcept {
    switch (health) {
        case StorageHealth::kUnknown: return "unknown";
        case StorageHealth::kHealthy: return "healthy";
        case StorageHealth::kLowSpace: return "low_space";
        case StorageHealth::kDegraded: return "degraded";
    }
    return "unknown";
}

StorageOverviewPresenter::StorageOverviewPresenter(const MountStateMonitor& monitor,
                                                   int low_space_threshold_percent)
    : monitor_(monitor),
      low_space_threshold_percent_(std::clamp(low_space_threshold_percent, 1, 50)) {}

StorageOverviewSummary StorageOverviewPresenter::Build() const {
    const auto snapshots = monitor_.List();
    StorageOverviewSummary summary;
    summary.volumes.reserve(snapshots.size());

    for (const auto& snap : snapshots) {
        StorageVolumeView view;
        view.mount_id = snap.mount_id;
        view.filesystem_type = snap.filesystem_type;
        view.state = snap.state;
        view.health = snap.health;
        view.mounted = snap.state == MountState::kMountedReadOnly ||
                       snap.state == MountState::kMountedReadWrite;
        view.writable = snap.state == MountState::kMountedReadWrite;

        if (snap.total_bytes > 0 && snap.available_bytes <= snap.total_bytes) {
            view.total_bytes = snap.total_bytes;
            view.available_bytes = snap.available_bytes;
            view.used_bytes = snap.total_bytes - snap.available_bytes;
            view.used_percent = static_cast<int>(
                (static_cast<long double>(view.used_bytes) * 100.0L) / static_cast<long double>(snap.total_bytes));
            const int free_percent = 100 - view.used_percent;
            view.low_space = snap.health == StorageHealth::kLowSpace ||
                             free_percent <= low_space_threshold_percent_;

            summary.total_bytes = SaturatingAdd(summary.total_bytes, snap.total_bytes);
            summary.available_bytes = SaturatingAdd(summary.available_bytes, snap.available_bytes);
        } else {
            view.low_space = snap.health == StorageHealth::kLowSpace;
        }

        if (view.mounted) ++summary.mounted_count;
        if (view.writable) ++summary.writable_count;
        if (view.state == MountState::kError) ++summary.error_count;
        summary.volumes.push_back(std::move(view));
    }

    std::sort(summary.volumes.begin(), summary.volumes.end(),
              [](const StorageVolumeView& a, const StorageVolumeView& b) {
                  return a.mount_id < b.mount_id;
              });
    return summary;
}

}  // namespace adamz::storage
