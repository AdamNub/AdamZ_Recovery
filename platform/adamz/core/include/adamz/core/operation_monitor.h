#pragma once

#include <cstdint>
#include <string>

#include "adamz/core/operation_state_machine.h"
#include "adamz/recovery/bridge.h"

namespace adamz::core {

struct MonitoredOperation {
    OperationSnapshot operation;
    recovery::OperationProgress progress;
    std::uint32_t percent{0};
    bool terminal{false};
};

class OperationMonitor {
public:
    OperationMonitor(OperationStateMachine& states,
                     recovery::IRecoveryBridge& bridge);

    // Poll validates bridge identity and progress bounds before updating the
    // lifecycle. A success outcome is not trusted until VerifyOperation passes.
    Result<MonitoredOperation> Poll(const OperationId& operation_id);

    // Requests cancellation only. The operation remains active until a later
    // Poll observes the bridge's terminal outcome.
    Result<bool> RequestCancellation(const OperationId& operation_id);

private:
    OperationStateMachine& states_;
    recovery::IRecoveryBridge& bridge_;
};

}  // namespace adamz::core
