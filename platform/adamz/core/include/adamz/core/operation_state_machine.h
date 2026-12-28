#pragma once

#include <map>
#include <mutex>
#include <string>

#include "adamz/core/types.h"

namespace adamz::core {

struct OperationSnapshot {
    OperationId id;
    OperationState state{OperationState::kCreated};
    std::string caller;
    std::string target;
    std::string last_error;
};

// Enforces legal lifecycle transitions. This class does not execute device I/O.
class OperationStateMachine {
public:
    Result<OperationSnapshot> Create(OperationId id, std::string caller,
                                     std::string target);
    Result<OperationSnapshot> Transition(const OperationId& id,
                                         OperationState next,
                                         std::string detail = {});
    Result<OperationSnapshot> Get(const OperationId& id) const;

private:
    static bool IsAllowed(OperationState from, OperationState to);
    mutable std::mutex mutex_;
    std::map<OperationId, OperationSnapshot> operations_;
};

}  // namespace adamz::core
