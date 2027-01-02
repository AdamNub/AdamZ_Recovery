#include "adamz/backup/backup_scheduler.h"

#include <cstdlib>
#include <iostream>

using namespace adamz::backup;

namespace {

void Check(bool value, const char* message) {
    if (!value) {
        std::cerr << "FAIL: " << message << '\n';
        std::exit(1);
    }
}

BackupSchedulePolicy MakePolicy() {
    BackupSchedulePolicy p;
    p.schedule_id = "weekly-boot";
    p.enabled = true;
    p.interval_hours = 24;
    p.min_battery_percent = 40;
    p.require_charging = true;
    p.require_verified_identity = true;
    p.max_retained_backups = 4;
    p.destination_reference = "opaque-dest-vault";
    p.partitions = {"boot", "userdata"};
    p.last_run_unix_seconds = 1000;
    return p;
}

}  // namespace

int main() {
    auto policy = MakePolicy();
    Check(ValidateBackupSchedulePolicy(policy).ok(), "valid schedule accepted");

    auto bad_destination = policy;
    bad_destination.destination_reference = "../outside";
    Check(!ValidateBackupSchedulePolicy(bad_destination).ok(),
          "path-like destination reference rejected");

    auto bad_interval = policy;
    bad_interval.interval_hours = 0;
    Check(!ValidateBackupSchedulePolicy(bad_interval).ok(), "zero interval rejected");

    auto bad_battery = policy;
    bad_battery.min_battery_percent = 5;
    Check(!ValidateBackupSchedulePolicy(bad_battery).ok(), "too-low battery threshold rejected");

    auto dup_part = policy;
    dup_part.partitions.push_back("boot");
    Check(!ValidateBackupSchedulePolicy(dup_part).ok(), "duplicate partition rejected");

    BackupScheduleContext ctx;
    ctx.now_unix_seconds = 1000 + 24ULL * 3600ULL;
    ctx.battery_percent = 80;
    ctx.charging = true;
    ctx.identity_verified = true;
    ctx.execution_supported = true;

    auto due = EvaluateBackupSchedule(policy, ctx);
    Check(due.should_run && due.reason == ScheduleDecisionReason::kDue, "eligible schedule due");

    auto disabled = policy;
    disabled.enabled = false;
    Check(EvaluateBackupSchedule(disabled, ctx).reason == ScheduleDecisionReason::kDisabled,
          "disabled schedule skipped");

    auto no_clock = ctx;
    no_clock.now_unix_seconds = 0;
    Check(EvaluateBackupSchedule(policy, no_clock).reason ==
              ScheduleDecisionReason::kClockUnavailable,
          "missing wall clock blocks scheduled execution");

    auto no_exec = ctx;
    no_exec.execution_supported = false;
    auto blocked_exec = EvaluateBackupSchedule(policy, no_exec);
    Check(!blocked_exec.should_run &&
              blocked_exec.reason == ScheduleDecisionReason::kExecutionUnsupported,
          "unsupported execution fails closed");

    auto unverified = ctx;
    unverified.identity_verified = false;
    Check(EvaluateBackupSchedule(policy, unverified).reason ==
              ScheduleDecisionReason::kIdentityUnverified,
          "unverified identity blocks schedule");

    auto low_bat = ctx;
    low_bat.battery_percent = 30;
    Check(EvaluateBackupSchedule(policy, low_bat).reason ==
              ScheduleDecisionReason::kBatteryUnknownOrLow,
          "low battery blocks schedule");

    auto not_charging = ctx;
    not_charging.charging = false;
    Check(EvaluateBackupSchedule(policy, not_charging).reason ==
              ScheduleDecisionReason::kChargingRequired,
          "unplugged blocks schedule");

    auto early = ctx;
    early.now_unix_seconds = 2000;
    auto early_decision = EvaluateBackupSchedule(policy, early);
    Check(!early_decision.should_run &&
              early_decision.reason == ScheduleDecisionReason::kNotDueYet &&
              early_decision.next_due_unix_seconds == 1000 + 24ULL * 3600ULL,
          "early schedule reports next due timestamp");

    std::cout << "All backup scheduler tests passed\n";
    return 0;
}
