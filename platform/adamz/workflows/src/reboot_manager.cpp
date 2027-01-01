#include "adamz/workflows/reboot_manager.h"

#include <algorithm>
#include <array>

namespace adamz::workflows {
namespace {

constexpr std::array<RebootTarget, 7> kAllTargets = {
    RebootTarget::kSystem,
    RebootTarget::kRecovery,
    RebootTarget::kBootloader,
    RebootTarget::kFastboot,
    RebootTarget::kDownload,
    RebootTarget::kEdl,
    RebootTarget::kPowerOff,
};

core::Error MakeError(core::ErrorCode code, const std::string& message) {
    return {code, message, "reboot-manager", false, false};
}

bool IsValidTarget(RebootTarget target) {
    return std::find(kAllTargets.begin(), kAllTargets.end(), target) != kAllTargets.end();
}

bool HasCapability(const std::vector<std::string>& available, const char* required) {
    return std::find(available.begin(), available.end(), std::string(required)) != available.end();
}

}  // namespace

const char* RebootTargetToId(RebootTarget target) noexcept {
    switch (target) {
        case RebootTarget::kSystem: return "system";
        case RebootTarget::kRecovery: return "recovery";
        case RebootTarget::kBootloader: return "bootloader";
        case RebootTarget::kFastboot: return "fastboot";
        case RebootTarget::kDownload: return "download";
        case RebootTarget::kEdl: return "edl";
        case RebootTarget::kPowerOff: return "poweroff";
    }
    return "unknown";
}

const char* RebootTargetToLabel(RebootTarget target) noexcept {
    switch (target) {
        case RebootTarget::kSystem: return "System";
        case RebootTarget::kRecovery: return "Recovery";
        case RebootTarget::kBootloader: return "Bootloader";
        case RebootTarget::kFastboot: return "Fastboot";
        case RebootTarget::kDownload: return "Download Mode";
        case RebootTarget::kEdl: return "EDL Mode";
        case RebootTarget::kPowerOff: return "Power Off";
    }
    return "Unknown";
}

const char* RebootTargetCapability(RebootTarget target) noexcept {
    switch (target) {
        case RebootTarget::kSystem: return "power.reboot.system";
        case RebootTarget::kRecovery: return "power.reboot.recovery";
        case RebootTarget::kBootloader: return "power.reboot.bootloader";
        case RebootTarget::kFastboot: return "power.reboot.fastboot";
        case RebootTarget::kDownload: return "power.reboot.download";
        case RebootTarget::kEdl: return "power.reboot.edl";
        case RebootTarget::kPowerOff: return "power.off";
    }
    return "";
}

RebootManager::RebootManager(IRebootExecutor& executor) : executor_(executor) {}

std::vector<RebootTargetOption> RebootManager::ListTargets(
    const std::vector<std::string>& available_capabilities) const {
    std::vector<RebootTargetOption> options;
    options.reserve(kAllTargets.size());
    for (RebootTarget target : kAllTargets) {
        const char* cap = RebootTargetCapability(target);
        options.push_back({
            target,
            RebootTargetToId(target),
            RebootTargetToLabel(target),
            cap,
            HasCapability(available_capabilities, cap),
            true,
        });
    }
    return options;
}

core::Result<bool> RebootManager::RequestReboot(
    RebootTarget target,
    const std::vector<std::string>& available_capabilities,
    bool user_confirmed,
    bool critical_operation_active) const {
    if (!IsValidTarget(target)) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kInvalidArgument, "Unknown reboot target"));
    }
    if (!HasCapability(available_capabilities, RebootTargetCapability(target))) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kUnsupportedCapability,
                      "Reboot target is not supported on this device"));
    }
    if (critical_operation_active) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kResourceBusy,
                      "Cannot reboot while a critical operation is active"));
    }
    if (!user_confirmed) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kAuthorizationRequired,
                      "User confirmation is required before rebooting"));
    }
    return executor_.Execute(target);
}

}  // namespace adamz::workflows
