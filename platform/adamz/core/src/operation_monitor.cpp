#include "adamz/core/operation_monitor.h"

#include <exception>

namespace adamz::core {
namespace {
Error MonitorError(ErrorCode code, const std::string& message,
                   bool partial = false) {
    return Error{code, message, "", false, partial};
}
}  // namespace

OperationMonitor::OperationMonitor(OperationStateMachine& states,
                                   recovery::IRecoveryBridge& bridge)
    : states_(states), bridge_(bridge) {}

Result<MonitoredOperation> OperationMonitor::Poll(
    const OperationId& operation_id) {
    auto current = states_.Get(operation_id);
    if (!current.ok()) {
        return Result<MonitoredOperation>::Failure(current.error());
    }
    if (current.value().state != OperationState::kRunning &&
        current.value().state != OperationState::kVerifying) {
        return Result<MonitoredOperation>::Failure(
            MonitorError(ErrorCode::kInvalidStateTransition,
                         "Only running or verifying operations can be monitored."));
    }

    Result<recovery::OperationProgress> progress = Result<recovery::OperationProgress>::Failure(
        MonitorError(ErrorCode::kIoFailure, "Progress query failed."));
    try {
        progress = bridge_.QueryProgress(operation_id);
    } catch (...) {
        auto recovery = states_.Transition(
            operation_id, OperationState::kRecoveryRequired,
            "Recovery Bridge progress query threw; operation state is unknown.");
        if (!recovery.ok()) return Result<MonitoredOperation>::Failure(recovery.error());
        return Result<MonitoredOperation>::Failure(
            MonitorError(ErrorCode::kIoFailure,
                         "Operation state is unknown; recovery is required."));
    }
    if (!progress.ok()) {
        auto recovery = states_.Transition(
            operation_id, OperationState::kRecoveryRequired,
            "Recovery Bridge could not establish the operation's current outcome.");
        if (!recovery.ok()) return Result<MonitoredOperation>::Failure(recovery.error());
        return Result<MonitoredOperation>::Failure(progress.error());
    }
    const auto& p = progress.value();
    if (p.operation_id != operation_id || p.total == 0 ||
        p.completed > p.total || p.phase.empty()) {
        auto recovery = states_.Transition(
            operation_id, OperationState::kRecoveryRequired,
            "Recovery Bridge returned mismatched or invalid operation progress.");
        if (!recovery.ok()) return Result<MonitoredOperation>::Failure(recovery.error());
        return Result<MonitoredOperation>::Failure(
            MonitorError(ErrorCode::kIntegrityFailure,
                         "Operation progress is untrusted; recovery is required."));
    }

    OperationSnapshot updated = current.value();
    switch (p.outcome) {
        case recovery::OperationOutcome::kInProgress:
            break;
        case recovery::OperationOutcome::kSucceeded: {
            if (updated.state == OperationState::kRunning) {
                auto verifying = states_.Transition(
                    operation_id, OperationState::kVerifying);
                if (!verifying.ok()) {
                    return Result<MonitoredOperation>::Failure(verifying.error());
                }
                updated = verifying.value();
            }
            Result<bool> verified = Result<bool>::Failure(
                MonitorError(ErrorCode::kIoFailure, "Completion verification failed."));
            try {
                verified = bridge_.VerifyOperation(operation_id);
            } catch (...) {
                auto recovery = states_.Transition(
                    operation_id, OperationState::kRecoveryRequired,
                    "Recovery Bridge completion verification threw; outcome is untrusted.");
                if (!recovery.ok()) return Result<MonitoredOperation>::Failure(recovery.error());
                return Result<MonitoredOperation>::Failure(
                    MonitorError(ErrorCode::kIoFailure,
                                 "Completion could not be verified; recovery is required."));
            }
            if (!verified.ok() || !verified.value()) {
                auto recovery = states_.Transition(
                    operation_id, OperationState::kRecoveryRequired,
                    "Bridge completion could not be verified; operation outcome is untrusted.");
                if (!recovery.ok()) {
                    return Result<MonitoredOperation>::Failure(recovery.error());
                }
                updated = recovery.value();
            } else {
                auto succeeded = states_.Transition(
                    operation_id, OperationState::kSucceeded);
                if (!succeeded.ok()) {
                    return Result<MonitoredOperation>::Failure(succeeded.error());
                }
                updated = succeeded.value();
            }
            break;
        }
        case recovery::OperationOutcome::kFailed: {
            auto failed = states_.Transition(operation_id, OperationState::kFailed,
                                              p.detail.empty() ? "Bridge reported failure." : p.detail);
            if (!failed.ok()) return Result<MonitoredOperation>::Failure(failed.error());
            updated = failed.value();
            break;
        }
        case recovery::OperationOutcome::kCancelled: {
            auto cancelled = states_.Transition(operation_id, OperationState::kCancelled,
                                                 p.detail);
            if (!cancelled.ok()) return Result<MonitoredOperation>::Failure(cancelled.error());
            updated = cancelled.value();
            break;
        }
        case recovery::OperationOutcome::kPartial: {
            auto partial = states_.Transition(operation_id, OperationState::kPartial,
                                               p.detail.empty() ? "Bridge reported partial completion." : p.detail);
            if (!partial.ok()) return Result<MonitoredOperation>::Failure(partial.error());
            updated = partial.value();
            break;
        }
        case recovery::OperationOutcome::kRecoveryRequired: {
            auto recovery = states_.Transition(
                operation_id, OperationState::kRecoveryRequired,
                p.detail.empty() ? "Bridge requires recovery action." : p.detail);
            if (!recovery.ok()) return Result<MonitoredOperation>::Failure(recovery.error());
            updated = recovery.value();
            break;
        }
        default: {
            auto recovery = states_.Transition(
                operation_id, OperationState::kRecoveryRequired,
                "Recovery Bridge returned an unknown operation outcome value.");
            if (!recovery.ok()) return Result<MonitoredOperation>::Failure(recovery.error());
            return Result<MonitoredOperation>::Failure(
                MonitorError(ErrorCode::kIntegrityFailure,
                             "Operation outcome is unknown; recovery is required."));
        }
    }

    const auto percent = static_cast<std::uint32_t>(
        (static_cast<long double>(p.completed) * 100.0L) /
        static_cast<long double>(p.total));
    const bool terminal = updated.state == OperationState::kSucceeded ||
        updated.state == OperationState::kFailed ||
        updated.state == OperationState::kCancelled ||
        updated.state == OperationState::kPartial ||
        updated.state == OperationState::kRecoveryRequired;
    return Result<MonitoredOperation>::Success(
        MonitoredOperation{updated, p, percent, terminal});
}

Result<bool> OperationMonitor::RequestCancellation(
    const OperationId& operation_id) {
    auto current = states_.Get(operation_id);
    if (!current.ok()) return Result<bool>::Failure(current.error());
    if (current.value().state != OperationState::kRunning) {
        return Result<bool>::Failure(
            MonitorError(ErrorCode::kInvalidStateTransition,
                         "Cancellation can only be requested for a running operation."));
    }
    try {
        return bridge_.RequestCancellation(operation_id);
    } catch (...) {
        return Result<bool>::Failure(
            MonitorError(ErrorCode::kIoFailure,
                         "Cancellation request failed; operation remains active until verified otherwise."));
    }
}

}  // namespace adamz::core
