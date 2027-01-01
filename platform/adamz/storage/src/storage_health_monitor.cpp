#include "adamz/storage/storage_health_monitor.h"

#include <algorithm>

namespace adamz::storage {
namespace {

void Escalate(HealthSeverity& target, HealthSeverity candidate) {
    if (static_cast<int>(candidate) > static_cast<int>(target)) {
        target = candidate;
    }
}

}  // namespace

const char* HealthSeverityToString(HealthSeverity severity) noexcept {
    switch (severity) {
        case HealthSeverity::kOk: return "ok";
        case HealthSeverity::kWarning: return "warning";
        case HealthSeverity::kCritical: return "critical";
    }
    return "unknown";
}

StorageHealthMonitor::StorageHealthMonitor(const MountStateMonitor& monitor,
                                           StorageHealthThresholds thresholds)
    : monitor_(monitor), thresholds_(thresholds) {
    thresholds_.warning_free_percent = std::clamp(thresholds_.warning_free_percent, 5, 50);
    thresholds_.critical_free_percent =
        std::clamp(thresholds_.critical_free_percent, 1, thresholds_.warning_free_percent);
}

SystemStorageHealthSummary StorageHealthMonitor::Evaluate(
    std::uint64_t now_unix_seconds) const {
    const auto snapshots = monitor_.List();
    SystemStorageHealthSummary summary;
    summary.volumes.reserve(snapshots.size());

    for (const auto& snap : snapshots) {
        StorageHealthReport report;
        report.mount_id = snap.mount_id;
        report.filesystem_type = snap.filesystem_type;
        report.state = snap.state;
        report.read_only = (snap.state == MountState::kMountedReadOnly);

        if (snap.state == MountState::kError) {
            Escalate(report.severity, HealthSeverity::kCritical);
            report.findings.push_back("mount_error");
        } else if (snap.state == MountState::kBusy) {
            Escalate(report.severity, HealthSeverity::kWarning);
            report.findings.push_back("mount_busy");
        } else if (snap.state == MountState::kMountedReadOnly) {
            Escalate(report.severity, HealthSeverity::kWarning);
            report.findings.push_back("mounted_read_only");
        }

        if (snap.health == StorageHealth::kDegraded) {
            Escalate(report.severity, HealthSeverity::kCritical);
            report.findings.push_back("storage_degraded");
        } else if (snap.health == StorageHealth::kLowSpace) {
            Escalate(report.severity, HealthSeverity::kWarning);
            report.findings.push_back("storage_low_space");
        }

        if (snap.total_bytes > 0 && snap.available_bytes <= snap.total_bytes) {
            report.free_percent = static_cast<int>(
                (snap.available_bytes * 100ULL) / snap.total_bytes);
            if (report.free_percent <= thresholds_.critical_free_percent) {
                Escalate(report.severity, HealthSeverity::kCritical);
                report.findings.push_back("critical_free_space");
            } else if (report.free_percent <= thresholds_.warning_free_percent) {
                Escalate(report.severity, HealthSeverity::kWarning);
                report.findings.push_back("low_free_space");
            }
        } else if (snap.state == MountState::kMountedReadOnly ||
                   snap.state == MountState::kMountedReadWrite) {
            Escalate(report.severity, HealthSeverity::kWarning);
            report.findings.push_back("capacity_unknown");
        }

        if (thresholds_.max_observation_age_seconds > 0 &&
            now_unix_seconds >= snap.observed_at_unix_seconds &&
            (now_unix_seconds - snap.observed_at_unix_seconds) >
                thresholds_.max_observation_age_seconds) {
            report.stale_observation = true;
            Escalate(report.severity, HealthSeverity::kWarning);
            report.findings.push_back("stale_observation");
        }

        Escalate(summary.overall, report.severity);
        summary.volumes.push_back(std::move(report));
    }

    std::sort(summary.volumes.begin(), summary.volumes.end(),
              [](const StorageHealthReport& a, const StorageHealthReport& b) {
                  return a.mount_id < b.mount_id;
              });
    return summary;
}

}  // namespace adamz::storage
