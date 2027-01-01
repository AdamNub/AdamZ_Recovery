#include "adamz/storage/storage_health_monitor.h"

#include <algorithm>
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

bool HasFinding(const StorageHealthReport& r, const std::string& f) {
    return std::find(r.findings.begin(), r.findings.end(), f) != r.findings.end();
}

MountSnapshot Snap(const std::string& id, MountState state, StorageHealth health,
                   std::uint64_t total, std::uint64_t avail, std::uint64_t ts) {
    MountSnapshot s;
    s.mount_id = id;
    s.location = {"prov", id};
    s.filesystem_type = "f2fs";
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
    Check(monitor.Update(Snap("data", MountState::kMountedReadWrite,
                              StorageHealth::kHealthy, 1000, 30, 1000)).ok(),
          "update data");
    Check(monitor.Update(Snap("system", MountState::kMountedReadOnly,
                              StorageHealth::kHealthy, 1000, 500, 500)).ok(),
          "update system");
    Check(monitor.Update(Snap("cache", MountState::kMountedReadWrite,
                              StorageHealth::kHealthy, 1000, 500, 1000)).ok(),
          "update cache");

    StorageHealthMonitor health(monitor, {15, 5, 300});
    auto summary = health.Evaluate(1050);
    Check(summary.overall == HealthSeverity::kCritical, "overall escalated to critical");
    Check(summary.volumes.size() == 3, "three volumes evaluated");

    // Sorted order: cache, data, system.
    Check(summary.volumes[0].mount_id == "cache" &&
              summary.volumes[0].severity == HealthSeverity::kOk,
          "cache healthy");
    Check(summary.volumes[1].mount_id == "data" &&
              summary.volumes[1].severity == HealthSeverity::kCritical &&
              HasFinding(summary.volumes[1], "critical_free_space"),
          "data critical free space detected");
    Check(summary.volumes[2].mount_id == "system" &&
              summary.volumes[2].read_only &&
              summary.volumes[2].stale_observation &&
              HasFinding(summary.volumes[2], "mounted_read_only") &&
              HasFinding(summary.volumes[2], "stale_observation"),
          "system read-only and stale detected");

    std::cout << "All storage health monitor tests passed\n";
    return 0;
}
