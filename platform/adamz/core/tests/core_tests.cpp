#include <cassert>
#include <iostream>

#include "adamz/core/capability_registry.h"
#include "adamz/core/operation_state_machine.h"
#include "adamz/recovery/bridge.h"
#include "adamz/security/policy.h"
#include "adamz/security/authorization.h"
#include "adamz/storage/storage.h"
#include "adamz/backup/backup.h"
#include "adamz/update/update.h"
#include "adamz/network/provider.h"
#include "adamz/plugins/plugin_manifest.h"
#include "adamz/remote/session.h"
#include "adamz/device/profile.h"

using adamz::core::Capability;
using adamz::core::CapabilityRegistry;
using adamz::core::CapabilityStatus;
using adamz::core::ErrorCode;
using adamz::core::OperationState;
using adamz::core::OperationStateMachine;

int main() {
    CapabilityRegistry capabilities;
    assert(capabilities.Register(Capability{
        "partition.metadata.read", CapabilityStatus::kSupportedTested,
        "mock-device", "test-fixture-001", "", 1}).ok());
    assert(capabilities.IsUsable("partition.metadata.read"));
    assert(!capabilities.IsUsable("partition.write"));
    auto unknown = capabilities.Query("partition.write");
    assert(!unknown.ok());
    assert(unknown.error().code == ErrorCode::kUnknownCapability);

    OperationStateMachine operations;
    assert(operations.Create("op-1", "ui.install", "package:test.zip").ok());
    assert(operations.Transition("op-1", OperationState::kPreflight).ok());
    assert(operations.Transition("op-1", OperationState::kAwaitingApproval).ok());
    assert(operations.Transition("op-1", OperationState::kRunning).ok());
    assert(operations.Transition("op-1", OperationState::kVerifying).ok());
    assert(operations.Transition("op-1", OperationState::kSucceeded).ok());

    auto terminal = operations.Transition("op-1", OperationState::kRunning);
    assert(!terminal.ok());
    assert(terminal.error().code == ErrorCode::kInvalidStateTransition);

    auto missing = operations.Get("missing");
    assert(!missing.ok());
    assert(missing.error().code == ErrorCode::kTargetNotFound);

    std::cout << "Adamz Core foundation tests passed.\n";
    return 0;
}
