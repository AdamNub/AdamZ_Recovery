#pragma once

#include <string>
#include <vector>

#include "adamz/core/types.h"

namespace adamz::workflows {

enum class RebootTarget {
    kSystem,
    kRecovery,
    kBootloader,
    kFastboot,
    kDownload,
    kEdl,
    kPowerOff,
};

struct RebootTargetOption {
    RebootTarget target{RebootTarget::kSystem};
    std::string id;
    std::string label;
    std::string required_capability;
    bool supported{false};
    bool requires_confirmation{true};
};

// Hardware/platform reboot adapter boundary.
// Implementations must invoke the platform power/reboot path safely.
class IRebootExecutor {
public:
    virtual ~IRebootExecutor() = default;
    virtual core::Result<bool> Execute(RebootTarget target) = 0;
};

const char* RebootTargetToId(RebootTarget target) noexcept;
const char* RebootTargetToLabel(RebootTarget target) noexcept;
const char* RebootTargetCapability(RebootTarget target) noexcept;

// Policy-checked reboot coordinator.
// Blocks unsupported targets, unconfirmed requests, and reboots during active
// critical operations (e.g. flashing, wiping, or backup commit).
class RebootManager final {
public:
    explicit RebootManager(IRebootExecutor& executor);

    std::vector<RebootTargetOption> ListTargets(
        const std::vector<std::string>& available_capabilities) const;

    core::Result<bool> RequestReboot(
        RebootTarget target,
        const std::vector<std::string>& available_capabilities,
        bool user_confirmed,
        bool critical_operation_active) const;

private:
    IRebootExecutor& executor_;
};

}  // namespace adamz::workflows
