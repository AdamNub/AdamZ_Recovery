#include "adamz/storage/storage_overview.h"

#include <cstdlib>
#include <iostream>

using namespace adamz::storage;

namespace {

void Check(bool value, const char* message) {
    if (!value) {
        std::cerr << "FAIL: " << message << '\n';
        std::exit(1);
    }
}

MountSnapshot MakeSnap(const std::string& mount_id,
                       const std::string& loc_id,
                       const std::string& fs,
                       MountState state,
                       StorageHealth health,
                       std::uint64_t total,
                       std::uint64_t avail,
                       std::uint64_t ts) {
    MountSnapshot s;
    s.mount_id = mount_id;
    s.location = {"test-provider", loc_id};
    s.filesystem_type = fs;
    s.state = state;
    s.health = health;
    s.total_bytes = total;
    s.available_bytes = avail;
    s.observed_at_unix_seconds = ts;
    return s;
}

}  // namespace

int main() {
    MountStateMonitor monitor;
    Check(monitor.Update(MakeSnap("userdata", "loc-1", "f2fs",
                                  MountState::kMountedReadWrite,
                                  StorageHealth::kHealthy,
                                  1000, 50, 10)).ok(),
          "update userdata");
    Check(monitor.Update(MakeSnap("system", "loc-2", "ext4",
                                  MountState::kMountedReadOnly,
                                  StorageHealth::kHealthy,
                                  2000, 1000, 10)).ok(),
          "update system");
    Check(monitor.Update(MakeSnap("sdcard", "loc-3", "exfat",
                                  MountState::kError,
                                  StorageHealth::kDegraded,
                                  0, 0, 10)).ok(),
          "update sdcard error");

    StorageOverviewPresenter presenter(monitor, 10);
    auto overview = presenter.Build();

    Check(overview.volumes.size() == 3, "all three mounts included");
    Check(overview.volumes[0].mount_id == "sdcard", "sorted by mount_id");
    Check(overview.volumes[1].mount_id == "system", "second is system");
    Check(overview.volumes[2].mount_id == "userdata", "third is userdata");

    Check(overview.mounted_count == 2, "two mounted volumes");
    Check(overview.writable_count == 1, "one writable volume");
    Check(overview.error_count == 1, "one error volume");
    Check(overview.total_bytes == 3000, "total bytes aggregated");
    Check(overview.available_bytes == 1050, "available bytes aggregated");

    Check(overview.volumes[0].used_percent == -1, "unknown capacity returns -1");
    Check(!overview.volumes[1].low_space && overview.volumes[1].used_percent == 50,
          "system usage 50% not low space");
    Check(overview.volumes[2].low_space && overview.volumes[2].used_percent == 95,
          "userdata 5% free flagged low space");

    MountStateMonitor huge_monitor;
    Check(huge_monitor.Update(MakeSnap("huge", "huge-loc", "ext4", MountState::kMountedReadOnly, StorageHealth::kHealthy, UINT64_MAX, UINT64_MAX - 1, 20)).ok(), "update huge volume");
    Check(huge_monitor.Update(MakeSnap("huge2", "huge-loc2", "ext4", MountState::kMountedReadOnly, StorageHealth::kHealthy, UINT64_MAX, UINT64_MAX, 20)).ok(), "update second huge volume");
    auto huge = StorageOverviewPresenter(huge_monitor).Build();
    Check(huge.volumes[0].used_percent == 0, "percentage calculation avoids multiplication overflow");
    Check(huge.total_bytes == UINT64_MAX && huge.available_bytes == UINT64_MAX, "aggregate capacity saturates instead of wrapping");

    Check(std::string(MountStateToString(MountState::kMountedReadOnly)) == "mounted_ro",
          "mount state string");
    Check(std::string(StorageHealthToString(StorageHealth::kLowSpace)) == "low_space",
          "storage health string");

    std::cout << "All storage overview tests passed\n";
    return 0;
}
