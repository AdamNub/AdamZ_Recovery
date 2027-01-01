#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "adamz/storage/mount_monitor.h"

namespace adamz::storage {

enum class HealthSeverity {
    kOk,
    kWarning,
    kCritical,
};

struct StorageHealthThresholds {
    int warning_free_percent{15};
    int critical_free_percent{5};
    std::uint64_t max_observation_age_seconds{300};
};

struct StorageHealthReport {
    std::string mount_id;
    std::string filesystem_type;
    MountState state{MountState::kUnknown};
    HealthSeverity severity{HealthSeverity::kOk};
    bool read_only{false};
    bool stale_observation{false};
    int free_percent{-1};  // -1 when capacity is unknown.
    std::vector<std::string> findings;
};

struct SystemStorageHealthSummary {
    HealthSeverity overall{HealthSeverity::kOk};
    std::vector<StorageHealthReport> volumes;
};

const char* HealthSeverityToString(HealthSeverity severity) noexcept;

// Evaluates MountStateMonitor snapshots against capacity, mount-state,
// read-only, and freshness thresholds. Pure read-only reporting layer.
class StorageHealthMonitor final {
public:
    explicit StorageHealthMonitor(const MountStateMonitor& monitor,
                                  StorageHealthThresholds thresholds = {});

    SystemStorageHealthSummary Evaluate(std::uint64_t now_unix_seconds) const;

private:
    const MountStateMonitor& monitor_;
    StorageHealthThresholds thresholds_;
};

}  // namespace adamz::storage
