#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "adamz/core/types.h"

namespace adamz::backup {

constexpr std::uint32_t kMinScheduleIntervalHours = 1;
constexpr std::uint32_t kMaxScheduleIntervalHours = 720;  // 30 days.
constexpr int kMinScheduleBatteryPercent = 20;
constexpr std::uint32_t kMaxRetainedScheduledBackups = 30;
constexpr std::size_t kMaxScheduledPartitions = 32;

struct BackupSchedulePolicy {
    std::string schedule_id;
    bool enabled{false};
    std::uint32_t interval_hours{24};
    int min_battery_percent{40};
    bool require_charging{true};
    bool require_verified_identity{true};
    std::uint32_t max_retained_backups{5};
    std::string destination_reference;
    std::vector<std::string> partitions;
    std::uint64_t last_run_unix_seconds{0};
};

struct BackupScheduleContext {
    std::uint64_t now_unix_seconds{0};
    int battery_percent{-1};  // -1 means unknown.
    bool charging{false};
    bool identity_verified{false};
    // Must be explicitly true only when a qualified execution backend is wired.
    bool execution_supported{false};
};

enum class ScheduleDecisionReason {
    kDue,
    kDisabled,
    kExecutionUnsupported,
    kClockUnavailable,
    kIdentityUnverified,
    kBatteryUnknownOrLow,
    kChargingRequired,
    kNotDueYet,
};

struct BackupScheduleDecision {
    bool should_run{false};
    ScheduleDecisionReason reason{ScheduleDecisionReason::kExecutionUnsupported};
    std::uint64_t next_due_unix_seconds{0};
};

const char* ScheduleReasonToString(ScheduleDecisionReason reason) noexcept;

core::Result<bool> ValidateBackupSchedulePolicy(const BackupSchedulePolicy& policy);

// Evaluates whether a configured backup schedule is eligible to execute.
// Fails closed whenever execution support, verified identity, battery, or charging
// safety gates are unsatisfied. Never creates files, wakes devices, or runs backups.
BackupScheduleDecision EvaluateBackupSchedule(const BackupSchedulePolicy& policy,
                                              const BackupScheduleContext& context);

}  // namespace adamz::backup
