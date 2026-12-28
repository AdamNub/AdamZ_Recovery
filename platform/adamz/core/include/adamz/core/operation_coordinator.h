#pragma once

#include <cstdint>
#include <string>

#include "adamz/core/capability_registry.h"
#include "adamz/core/operation_state_machine.h"
#include "adamz/recovery/bridge.h"
#include "adamz/security/authorization.h"
#include "adamz/security/policy.h"

namespace adamz::core {

struct OperationRequest {
    OperationId operation_id;
    std::string caller_id;
    CapabilityId required_capability;
    std::string operation_type;
    std::string logical_target;
    std::string parameters_fingerprint;
    security::RiskLevel risk{security::RiskLevel::kCritical};
    std::string approval_reference;
    std::uint64_t now_unix_seconds{0};
};

struct OperationSubmission {
    OperationSnapshot snapshot;
    recovery::BridgeResult bridge_result;
    recovery::PreflightEvidence preflight;
};

class OperationCoordinator {
public:
    OperationCoordinator(CapabilityRegistry& capabilities,
                         OperationStateMachine& states,
                         security::PolicyEngine& policy,
                         security::AuthorizationRegistry& authorizations,
                         recovery::IRecoveryBridge& bridge);

    // Runs identity and preflight checks, applies policy, consumes any
    // required one-time approval, then submits through the Recovery Bridge.
    // It never exposes raw block paths or directly performs device I/O.
    Result<OperationSubmission> Submit(const OperationRequest& request);

private:
    CapabilityRegistry& capabilities_;
    OperationStateMachine& states_;
    security::PolicyEngine& policy_;
    security::AuthorizationRegistry& authorizations_;
    recovery::IRecoveryBridge& bridge_;
};

}  // namespace adamz::core
