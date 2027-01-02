#include "adamz/core/operation_coordinator.h"

#include <exception>

namespace adamz::core {
namespace {
Error MakeError(ErrorCode code, const std::string& message,
                bool partial = false) {
    return Error{code, message, "", false, partial};
}

security::RiskLevel DeriveRiskLevel(const OperationRequest& request) {
    const bool known_read_only_operation =
        request.operation_type == "inspect" ||
        request.operation_type == "get_status" ||
        request.operation_type == "list_files" ||
        request.operation_type == "read_file" ||
        request.operation_type == "download_log";
    const bool known_read_only_capability =
        request.required_capability == "partition.metadata.read" ||
        request.required_capability == "device.inspect" ||
        request.required_capability == "storage.read" ||
        request.required_capability == "logs.read";
    // Read-only requires both independently allowlisted dimensions. Every
    // other operation is conservatively critical until a reviewed policy
    // explicitly assigns a narrower risk.
    return known_read_only_operation && known_read_only_capability
        ? security::RiskLevel::kReadOnly
        : security::RiskLevel::kCritical;
}
}  // namespace

OperationCoordinator::OperationCoordinator(
    CapabilityRegistry& capabilities, OperationStateMachine& states,
    security::PolicyEngine& policy,
    security::AuthorizationRegistry& authorizations,
    security::SecurityAuditLog& audit_log,
    IOperationReadinessGate& readiness_gate,
    recovery::GuardedRecoveryBridge& bridge)
    : capabilities_(capabilities), states_(states), policy_(policy),
      authorizations_(authorizations), audit_log_(audit_log),
      readiness_gate_(readiness_gate), bridge_(bridge) {}

Result<OperationSubmission> OperationCoordinator::Submit(
    const OperationRequest& request) {
    if (request.operation_id.empty() || request.caller_id.empty() ||
        request.required_capability.empty() || request.operation_type.empty() ||
        request.logical_target.empty() || request.parameters_fingerprint.empty()) {
        return Result<OperationSubmission>::Failure(
            MakeError(ErrorCode::kInvalidArgument,
                      "Operation identity, capability, target and parameter fingerprint are required."));
    }

    bool submission_started = false;
    const auto best_effort_transition = [&](OperationState state,
                                            const std::string& detail) noexcept {
        try {
            (void)states_.Transition(request.operation_id, state, detail);
        } catch (...) {
            // Preserve the original failure. A failed state-store lock must
            // never let an exception escape the security boundary.
        }
    };
    try {
    auto created = states_.Create(request.operation_id, request.caller_id,
                                  request.logical_target);
    if (!created.ok()) {
        return Result<OperationSubmission>::Failure(created.error());
    }

    // Audit is mandatory: if the sink cannot persist the request record, no
    // device operation may proceed.
    if (!audit_log_.Record(request.caller_id, "operation.request",
                           request.logical_target, "pending",
                           "request_received")) {
        states_.Transition(request.operation_id, OperationState::kFailed,
                           "Security audit sink rejected the request record.");
        return Result<OperationSubmission>::Failure(
            MakeError(ErrorCode::kIoFailure,
                      "Security audit is unavailable; operation was not submitted."));
    }

    auto capability = capabilities_.Query(request.required_capability);
    if (!capability.ok() ||
        capability.value().status != CapabilityStatus::kSupportedTested) {
        states_.Transition(request.operation_id, OperationState::kFailed,
                           "Required capability is not validated as tested.");
        return Result<OperationSubmission>::Failure(
            MakeError(capability.ok() ? ErrorCode::kUnsupportedCapability
                                      : ErrorCode::kUnknownCapability,
                      "Operation requires a registered, tested capability."));
    }

    auto identity = bridge_.QueryIdentity();
    if (!identity.ok() || !identity.value().verified ||
        identity.value().codename.empty() || identity.value().hardware_id.empty()) {
        states_.Transition(request.operation_id, OperationState::kFailed,
                           "Device identity verification failed.");
        return Result<OperationSubmission>::Failure(
            MakeError(ErrorCode::kDeviceIdentityMismatch,
                      "Recovery Bridge did not provide a verified device identity."));
    }

    // Core derives risk independently of caller/UI input. Pass only this
    // normalized request to downstream readiness checks so a forged UI risk
    // label cannot weaken device-side safety decisions.
    const auto effective_risk = DeriveRiskLevel(request);
    OperationRequest normalized_request = request;
    normalized_request.risk = effective_risk;

    // A fresh device-framework assessment is mandatory for every operation.
    // Match its hardware identity to the bridge identity before any approval
    // can be consumed or any operation can reach the bridge.
    const auto readiness = readiness_gate_.Check(normalized_request);
    if (!readiness.ready || readiness.hardware_id != identity.value().hardware_id ||
        readiness.evidence_reference.empty()) {
        states_.Transition(request.operation_id, OperationState::kFailed,
                           readiness.reason.empty()
                               ? "Fresh device compatibility gate denied the operation."
                               : readiness.reason);
        return Result<OperationSubmission>::Failure(
            MakeError(ErrorCode::kPreconditionFailed,
                      "Fresh device compatibility gate denied or could not verify the operation."));
    }

    auto preflight_state = states_.Transition(request.operation_id,
                                               OperationState::kPreflight);
    if (!preflight_state.ok()) {
        return Result<OperationSubmission>::Failure(preflight_state.error());
    }

    auto preflight = bridge_.Preflight(request.operation_type,
                                       request.logical_target);
    if (!preflight.ok() || !preflight.value().passed ||
        !preflight.value().blockers.empty() ||
        preflight.value().device_identity_reference.empty() ||
        preflight.value().target_reference.empty() ||
        preflight.value().capability_reference.empty()) {
        states_.Transition(request.operation_id, OperationState::kFailed,
                           "Preflight did not provide complete passing evidence.");
        return Result<OperationSubmission>::Failure(
            MakeError(ErrorCode::kPreconditionFailed,
                      "Operation preflight failed or its evidence was incomplete."));
    }

    security::PolicyRequest policy_request{};
    policy_request.caller_id = request.caller_id;
    policy_request.capability = request.required_capability;
    policy_request.operation_type = request.operation_type;
    policy_request.target = request.logical_target;
    policy_request.parameters_fingerprint = request.parameters_fingerprint;
    policy_request.risk = effective_risk;
    policy_request.device_identity_verified = true;
    policy_request.preflight_passed = true;

    if (effective_risk == security::RiskLevel::kHigh ||
        effective_risk == security::RiskLevel::kCritical) {
        auto waiting = states_.Transition(request.operation_id,
                                          OperationState::kAwaitingApproval);
        if (!waiting.ok()) {
            return Result<OperationSubmission>::Failure(waiting.error());
        }
        security::ApprovalScope scope{
            request.caller_id, request.operation_type, request.logical_target,
            request.parameters_fingerprint, 0};
        auto approved = authorizations_.ConsumeApproval(
            request.approval_reference, scope);
        if (!approved.ok()) {
            states_.Transition(request.operation_id, OperationState::kFailed,
                               "Required approval was absent, expired, or out of scope.");
            return Result<OperationSubmission>::Failure(approved.error());
        }
        policy_request.approval_present = true;
        policy_request.approval_scope_matches = true;
    }

    const auto decision = policy_.Evaluate(policy_request);
    if (decision.decision != security::Decision::kAllow) {
        states_.Transition(request.operation_id, OperationState::kFailed,
                           decision.reason);
        return Result<OperationSubmission>::Failure(
            MakeError(ErrorCode::kPolicyDenied, decision.reason));
    }

    // Persist the allow decision before crossing the recovery boundary. Audit
    // failure is fail-closed and guarantees the bridge is not invoked.
    if (!audit_log_.Record(request.caller_id, "operation.submit",
                           request.logical_target, "allow",
                           "policy_and_approval_passed")) {
        states_.Transition(request.operation_id, OperationState::kFailed,
                           "Security audit sink rejected the authorization decision.");
        return Result<OperationSubmission>::Failure(
            MakeError(ErrorCode::kIoFailure,
                      "Security audit could not record authorization; operation was not submitted."));
    }

    auto running = states_.Transition(request.operation_id,
                                      OperationState::kRunning);
    if (!running.ok()) {
        return Result<OperationSubmission>::Failure(running.error());
    }

    // From this point onward, an exception or ambiguous result means the
    // bridge may have accepted work. Never report a definite failure.
    submission_started = true;
    auto submitted = bridge_.SubmitApprovedOperation(
        request.operation_type, request.logical_target,
        request.parameters_fingerprint, request.approval_reference);
    if (!submitted.ok()) {
        // An error result does not prove that the platform did not start work.
        states_.Transition(request.operation_id, OperationState::kRecoveryRequired,
                           "Recovery Bridge returned an error with an unknown submission outcome.");
        return Result<OperationSubmission>::Failure(
            MakeError(ErrorCode::kIoFailure,
                      "Submission outcome is unknown; recovery is required."));
    }
    if (!submitted.value().accepted) {
        states_.Transition(request.operation_id, OperationState::kFailed,
                           "Recovery Bridge explicitly rejected the submission.");
        return Result<OperationSubmission>::Failure(
            MakeError(ErrorCode::kIoFailure,
                      "Recovery Bridge rejected the requested operation."));
    }
    if (submitted.value().operation_id != request.operation_id) {
        states_.Transition(request.operation_id, OperationState::kRecoveryRequired,
                           "Recovery Bridge accepted a mismatched operation identifier.");
        return Result<OperationSubmission>::Failure(
            MakeError(ErrorCode::kIntegrityFailure,
                      "Submission identity mismatch; recovery is required."));
    }

    auto snapshot = states_.Get(request.operation_id);
    if (!snapshot.ok()) {
        return Result<OperationSubmission>::Failure(snapshot.error());
    }
    return Result<OperationSubmission>::Success(OperationSubmission{
        snapshot.value(), submitted.value(), preflight.value()});
    } catch (const std::exception&) {
        best_effort_transition(
            submission_started ? OperationState::kRecoveryRequired
                               : OperationState::kFailed,
            submission_started
                ? "Recovery Bridge submission outcome is unknown after an exception."
                : "Operation coordinator dependency threw before submission.");
        return Result<OperationSubmission>::Failure(
            MakeError(ErrorCode::kIoFailure,
                submission_started
                    ? "Submission outcome is unknown; recovery is required."
                    : "Operation was denied because a coordinator dependency failed."));
    } catch (...) {
        best_effort_transition(
            submission_started ? OperationState::kRecoveryRequired
                               : OperationState::kFailed,
            submission_started
                ? "Recovery Bridge submission outcome is unknown after an exception."
                : "Operation coordinator dependency threw before submission.");
        return Result<OperationSubmission>::Failure(
            MakeError(ErrorCode::kIoFailure,
                submission_started
                    ? "Submission outcome is unknown; recovery is required."
                    : "Operation was denied because a coordinator dependency failed."));
    }
}

}  // namespace adamz::core
