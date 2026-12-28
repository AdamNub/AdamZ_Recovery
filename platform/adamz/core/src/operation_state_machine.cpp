#include "adamz/core/operation_state_machine.h"

#include <map>
#include <utility>

namespace adamz::core {
namespace {
Error Invalid(std::string message) {
    return Error{ErrorCode::kInvalidArgument, std::move(message), "", false, false};
}
}  // namespace

bool OperationStateMachine::IsAllowed(OperationState from, OperationState to) {
    switch (from) {
        case OperationState::kCreated:
            return to == OperationState::kPreflight || to == OperationState::kFailed;
        case OperationState::kPreflight:
            return to == OperationState::kAwaitingApproval ||
                   to == OperationState::kRunning || to == OperationState::kFailed;
        case OperationState::kAwaitingApproval:
            return to == OperationState::kRunning || to == OperationState::kCancelled ||
                   to == OperationState::kFailed;
        case OperationState::kRunning:
            return to == OperationState::kVerifying || to == OperationState::kSucceeded ||
                   to == OperationState::kFailed || to == OperationState::kCancelled ||
                   to == OperationState::kPartial ||
                   to == OperationState::kRecoveryRequired;
        case OperationState::kVerifying:
            return to == OperationState::kSucceeded || to == OperationState::kFailed ||
                   to == OperationState::kPartial ||
                   to == OperationState::kRecoveryRequired;
        case OperationState::kSucceeded:
        case OperationState::kFailed:
        case OperationState::kCancelled:
        case OperationState::kPartial:
        case OperationState::kRecoveryRequired:
            return false;
    }
    return false;
}

Result<OperationSnapshot> OperationStateMachine::Create(
    OperationId id, std::string caller, std::string target) {
    if (id.empty() || caller.empty() || target.empty()) {
        return Result<OperationSnapshot>::Failure(
            Invalid("Operation ID, caller, and target are required."));
    }

    std::lock_guard<std::mutex> lock(mutex_);
    if (operations_.find(id) != operations_.end()) {
        return Result<OperationSnapshot>::Failure(
            Invalid("Operation ID already exists."));
    }

    OperationSnapshot snapshot{std::move(id), OperationState::kCreated,
                               std::move(caller), std::move(target), ""};
    const auto key = snapshot.id;
    operations_.emplace(key, snapshot);
    return Result<OperationSnapshot>::Success(snapshot);
}

Result<OperationSnapshot> OperationStateMachine::Transition(
    const OperationId& id, OperationState next, std::string detail) {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto found = operations_.find(id);
    if (found == operations_.end()) {
        return Result<OperationSnapshot>::Failure(
            Error{ErrorCode::kTargetNotFound, "Operation ID was not found.",
                  "", false, false});
    }

    if (!IsAllowed(found->second.state, next)) {
        return Result<OperationSnapshot>::Failure(
            Error{ErrorCode::kInvalidStateTransition,
                  "Requested operation state transition is not permitted.",
                  "", false, false});
    }

    found->second.state = next;
    if (next == OperationState::kFailed ||
        next == OperationState::kPartial ||
        next == OperationState::kRecoveryRequired) {
        found->second.last_error = std::move(detail);
    }
    return Result<OperationSnapshot>::Success(found->second);
}

Result<OperationSnapshot> OperationStateMachine::Get(const OperationId& id) const {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto found = operations_.find(id);
    if (found == operations_.end()) {
        return Result<OperationSnapshot>::Failure(
            Error{ErrorCode::kTargetNotFound, "Operation ID was not found.",
                  "", false, false});
    }
    return Result<OperationSnapshot>::Success(found->second);
}

}  // namespace adamz::core
