#include "adamz/backup/backup_scheduler.h"

#include <algorithm>
#include <limits>
#include <set>

namespace adamz::backup {
namespace {

core::Error MakeError(core::ErrorCode code, const std::string& message) {
    return {code, message, "backup-scheduler", false, false};
}

bool IsSafeToken(const std::string& value, std::size_t max_len) {
    if (value.empty() || value.size() > max_len) return false;
    return std::all_of(value.begin(), value.end(), [](unsigned char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
               (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.';
    });
}

std::uint64_t ComputeNextDue(const BackupSchedulePolicy& policy) {
    const std::uint64_t interval_seconds =
        static_cast<std::uint64_t>(policy.interval_hours) * 3600ULL;
    if (policy.last_run_unix_seconds == 0) return 0;
    if (policy.last_run_unix_seconds >
        std::numeric_limits<std::uint64_t>::max() - interval_seconds) {
        return std::numeric_limits<std::uint64_t>::max();
    }
    return policy.last_run_unix_seconds + interval_seconds;
}

}  // namespace

const char* ScheduleReasonToString(ScheduleDecisionReason reason) noexcept {
    switch (reason) {
        case ScheduleDecisionReason::kDue: return "due";
        case ScheduleDecisionReason::kDisabled: return "disabled";
        case ScheduleDecisionReason::kExecutionUnsupported: return "execution_unsupported";
        case ScheduleDecisionReason::kClockUnavailable: return "clock_unavailable";
        case ScheduleDecisionReason::kIdentityUnverified: return "identity_unverified";
        case ScheduleDecisionReason::kBatteryUnknownOrLow: return "battery_unknown_or_low";
        case ScheduleDecisionReason::kChargingRequired: return "charging_required";
        case ScheduleDecisionReason::kNotDueYet: return "not_due_yet";
    }
    return "unknown";
}

core::Result<bool> ValidateBackupSchedulePolicy(const BackupSchedulePolicy& policy) {
    if (!IsSafeToken(policy.schedule_id, 64)) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kInvalidArgument, "Schedule ID is invalid"));
    }
    if (policy.interval_hours < kMinScheduleIntervalHours ||
        policy.interval_hours > kMaxScheduleIntervalHours) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kInvalidArgument, "Schedule interval out of bounds"));
    }
    if (policy.min_battery_percent < kMinScheduleBatteryPercent ||
        policy.min_battery_percent > 100) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kInvalidArgument, "Minimum battery threshold out of bounds"));
    }
    if (policy.max_retained_backups == 0 ||
        policy.max_retained_backups > kMaxRetainedScheduledBackups) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kInvalidArgument, "Retention count out of bounds"));
    }
    if (policy.destination_reference.empty() || policy.destination_reference.size() > 256 ||
        !std::all_of(policy.destination_reference.begin(), policy.destination_reference.end(),
                     [](unsigned char c) {
                         return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                                (c >= '0' && c <= '9') || c == '_' || c == '-' ||
                                c == '.' || c == ':';
                     })) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kInvalidArgument,
                      "Destination reference must be a bounded opaque token"));
    }
    if (policy.partitions.empty() || policy.partitions.size() > kMaxScheduledPartitions) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kInvalidArgument, "Partition list size out of bounds"));
    }
    std::set<std::string> seen;
    for (const auto& partition : policy.partitions) {
        if (!IsSafeToken(partition, 64) || !seen.insert(partition).second) {
            return core::Result<bool>::Failure(
                MakeError(core::ErrorCode::kInvalidArgument,
                          "Partition name is invalid or duplicated"));
        }
    }
    return core::Result<bool>::Success(true);
}

BackupScheduleDecision EvaluateBackupSchedule(const BackupSchedulePolicy& policy,
                                              const BackupScheduleContext& context) {
    const std::uint64_t next_due = ComputeNextDue(policy);
    if (!policy.enabled) {
        return {false, ScheduleDecisionReason::kDisabled, next_due};
    }
    if (!context.execution_supported) {
        return {false, ScheduleDecisionReason::kExecutionUnsupported, next_due};
    }
    if (context.now_unix_seconds == 0) {
        return {false, ScheduleDecisionReason::kClockUnavailable, next_due};
    }
    if (policy.require_verified_identity && !context.identity_verified) {
        return {false, ScheduleDecisionReason::kIdentityUnverified, next_due};
    }
    if (context.battery_percent < policy.min_battery_percent ||
        context.battery_percent > 100) {
        return {false, ScheduleDecisionReason::kBatteryUnknownOrLow, next_due};
    }
    if (policy.require_charging && !context.charging) {
        return {false, ScheduleDecisionReason::kChargingRequired, next_due};
    }
    if (next_due > 0 && context.now_unix_seconds < next_due) {
        return {false, ScheduleDecisionReason::kNotDueYet, next_due};
    }
    return {true, ScheduleDecisionReason::kDue, next_due};
}

}  // namespace adamz::backup
