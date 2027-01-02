#include <cassert>
#include <iostream>
#include <stdexcept>
#include <type_traits>
#include <vector>

#include "adamz/core/capability_registry.h"
#include "adamz/core/operation_state_machine.h"
#include "adamz/core/operation_coordinator.h"
#include "adamz/core/operation_monitor.h"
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

static_assert(!std::is_constructible_v<
    adamz::core::OperationCoordinator,
    adamz::core::CapabilityRegistry&,
    adamz::core::OperationStateMachine&,
    adamz::security::PolicyEngine&,
    adamz::security::AuthorizationRegistry&,
    adamz::security::SecurityAuditLog&,
    adamz::core::IOperationReadinessGate&,
    adamz::recovery::IRecoveryBridge&>,
    "OperationCoordinator must require GuardedRecoveryBridge");

class MemoryAuditSink final : public adamz::security::IAuditSink {
public:
    bool Append(const adamz::security::AuditEvent& event) override {
        if (event.action == fail_action) return false;
        events.push_back(event);
        return true;
    }
    std::string fail_action;
    std::vector<adamz::security::AuditEvent> events;
};

class FixedAuditClock final : public adamz::security::IAuditClock {
public:
    std::uint64_t NowSeconds() const override { return 1234; }
};

class FixedMonotonicClock final : public adamz::security::ITrustedMonotonicClock {
public:
    std::uint64_t NowSeconds() const override { return now; }
    std::uint64_t now{1000};
};

class MockUserPresenceVerifier final : public adamz::security::ITrustedUserPresenceVerifier {
public:
    adamz::core::Result<bool> VerifyAndConsume(
        const adamz::security::ApprovalScope& scope,
        const std::string& evidence_reference,
        std::uint64_t now_monotonic_seconds) override {
        ++verification_count;
        const bool valid = allow && !evidence_reference.empty() &&
            evidence_reference == expected_evidence &&
            scope.operation_type == expected_operation &&
            now_monotonic_seconds < scope.expires_at_monotonic_seconds;
        return valid
            ? adamz::core::Result<bool>::Success(true)
            : adamz::core::Result<bool>::Failure(
                adamz::core::Error{adamz::core::ErrorCode::kPolicyDenied,
                    "mock trusted-presence evidence rejected", "", false, false});
    }
    std::string expected_evidence{"local-presence:fixture"};
    std::string expected_operation{"wipe"};
    bool allow{true};
    int verification_count{0};
};

class MockReadinessGate final : public adamz::core::IOperationReadinessGate {
public:
    adamz::core::OperationReadiness Check(
        const adamz::core::OperationRequest& request) override {
        ++checks;
        observed_risk = request.risk;
        if (throw_on_check) throw std::runtime_error("readiness fixture failure");
        const bool safe = allowed && hardware_id == "fixture-hw-01" &&
            request.risk == adamz::security::RiskLevel::kReadOnly &&
            request.operation_type == "inspect";
        return {safe, hardware_id, safe ? "compatibility:evidence" : "",
                safe ? "fixture ready" : "fixture denied"};
    }
    std::string hardware_id{"fixture-hw-01"};
    bool allowed{true};
    bool throw_on_check{false};
    adamz::security::RiskLevel observed_risk{adamz::security::RiskLevel::kCritical};
    int checks{0};
};

class MockRecoveryBridge final : public adamz::recovery::IRecoveryBridge {
public:
    adamz::core::Result<adamz::recovery::DeviceIdentity> QueryIdentity() override {
        return adamz::core::Result<adamz::recovery::DeviceIdentity>::Success(
            {"Test", "Fixture", "mock-device", "fixture-hw-01", true});
    }
    adamz::core::Result<std::vector<adamz::recovery::PartitionInfo>> QueryPartitions() override {
        return adamz::core::Result<std::vector<adamz::recovery::PartitionInfo>>::Success(
            {{"cache", 4096, "ext4", true, false, "catalog-cache"}});
    }
    adamz::core::Result<adamz::recovery::PreflightEvidence> Preflight(
        const std::string&, const std::string& target) override {
        return adamz::core::Result<adamz::recovery::PreflightEvidence>::Success(
            {true, "identity-evidence", "target-" + target, "capability-evidence", {}, {}});
    }
    adamz::core::Result<adamz::recovery::BridgeResult> SubmitApprovedOperation(
        const std::string&, const std::string&, const std::string&,
        const std::string&) override {
        ++submit_count;
        if (throw_on_submit) throw std::runtime_error("bridge submission fixture failure");
        if (return_submit_error)
            return adamz::core::Result<adamz::recovery::BridgeResult>::Failure(
                {adamz::core::ErrorCode::kIoFailure, "ambiguous bridge error", "", false, false});
        return adamz::core::Result<adamz::recovery::BridgeResult>::Success(
            {true, mismatch_submit_id ? "unexpected-operation" : submitted_id, "mock-diagnostic"});
    }
    adamz::core::Result<adamz::recovery::OperationProgress> QueryProgress(
        const adamz::core::OperationId& id) override {
        if (throw_on_progress) throw std::runtime_error("progress query fixture failure");
        if (return_progress_error)
            return adamz::core::Result<adamz::recovery::OperationProgress>::Failure(
                {adamz::core::ErrorCode::kIoFailure, "progress unavailable", "", false, false});
        if (invalid_progress_outcome)
            return adamz::core::Result<adamz::recovery::OperationProgress>::Success(
                {id, progress_completed, 1, "mock-phase",
                 static_cast<adamz::recovery::OperationOutcome>(99), "mock detail"});
        if (mismatch_progress_id)
            return adamz::core::Result<adamz::recovery::OperationProgress>::Success(
                {"unexpected-operation", progress_completed, 1, "mock-phase", progress_outcome, "mock detail"});
        return adamz::core::Result<adamz::recovery::OperationProgress>::Success(
            {id, progress_completed, 1, "mock-phase", progress_outcome, "mock detail"});
    }
    adamz::core::Result<bool> RequestCancellation(
        const adamz::core::OperationId&) override {
        if (throw_on_cancel) throw std::runtime_error("cancellation fixture failure");
        cancellation_requested = true;
        return adamz::core::Result<bool>::Success(true);
    }
    adamz::core::Result<bool> VerifyOperation(
        const adamz::core::OperationId&) override {
        if (throw_on_verify) throw std::runtime_error("verification fixture failure");
        return adamz::core::Result<bool>::Success(verification_passes);
    }
    std::string submitted_id{"op-coordinator"};
    int submit_count{0};
    bool throw_on_submit{false};
    bool return_submit_error{false};
    bool mismatch_submit_id{false};
    bool throw_on_progress{false};
    bool return_progress_error{false};
    bool mismatch_progress_id{false};
    bool invalid_progress_outcome{false};
    bool throw_on_verify{false};
    bool throw_on_cancel{false};
    std::uint64_t progress_completed{0};
    adamz::recovery::OperationOutcome progress_outcome{
        adamz::recovery::OperationOutcome::kInProgress};
    bool verification_passes{true};
    bool cancellation_requested{false};
};

int main() {
    CapabilityRegistry capabilities;
    assert(capabilities.Register(Capability{
        "partition.metadata.read", CapabilityStatus::kSupportedTested,
        "mock-device", "test-fixture-001", "", 1}).ok());
    assert(capabilities.IsUsable("partition.metadata.read"));
    // A second provider must not silently replace a tested capability with a
    // different provider or weaker status. Explicit replacement needs a
    // separately reviewed API and lifecycle.
    auto duplicate_capability = capabilities.Register(Capability{
        "partition.metadata.read", CapabilityStatus::kSupportedUntested,
        "untrusted-replacement", "test-fixture-002", "", 1});
    assert(!duplicate_capability.ok());
    assert(duplicate_capability.error().code == ErrorCode::kResourceBusy);
    assert(capabilities.Query("partition.metadata.read").value().provider == "mock-device");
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

    adamz::security::PolicyEngine policy;
    adamz::security::PolicyRequest policy_request{};
    policy_request.caller_id = "ui.wipe";
    policy_request.capability = "partition.wipe";
    policy_request.operation_type = "wipe";
    policy_request.target = "cache";
    policy_request.device_identity_verified = true;
    policy_request.preflight_passed = true;
    policy_request.risk = adamz::security::RiskLevel::kCritical;
    assert(policy.Evaluate(policy_request).decision ==
           adamz::security::Decision::kRequireApproval);

    // A caller cannot downgrade a mutating operation by supplying a
    // read-only risk label or an unrecognized capability.
    auto forged_policy_request = policy_request;
    forged_policy_request.operation_type = "wipe";
    forged_policy_request.capability = "partition.wipe";
    forged_policy_request.risk = adamz::security::RiskLevel::kReadOnly;
    assert(policy.Evaluate(forged_policy_request).decision ==
           adamz::security::Decision::kRequireApproval);

    MockUserPresenceVerifier presence_verifier;
    FixedMonotonicClock authorization_clock;
    adamz::security::AuthorizationRegistry approvals(
        presence_verifier, authorization_clock);
    adamz::security::ApprovalScope scope{
        "ui.wipe", "wipe", "cache", "sha256:params-a", 1100};
    assert(!approvals.RegisterApproval("grant-1", scope, "").ok());
    presence_verifier.allow = false;
    assert(!approvals.RegisterApproval("grant-1", scope, "local-presence:fixture").ok());
    presence_verifier.allow = true;
    assert(approvals.RegisterApproval("grant-1", scope,
        "local-presence:fixture").ok());
    assert(presence_verifier.verification_count == 2);
    assert(approvals.RegisterApproval("grant-revoked", scope,
        "local-presence:fixture").ok());
    assert(approvals.Revoke("grant-revoked"));
    assert(!approvals.ConsumeApproval("grant-revoked", scope).ok());
    assert(!approvals.RegisterApproval("grant-revoked", scope,
        "local-presence:fixture").ok());
    auto long_lived_scope = scope;
    long_lived_scope.expires_at_monotonic_seconds = 1121;
    assert(!approvals.RegisterApproval("grant-too-long", long_lived_scope,
        "local-presence:fixture").ok());
    auto control_scope = scope;
    control_scope.caller_id = std::string("ui.wipe") + static_cast<char>(1) + "forged";
    assert(!approvals.RegisterApproval("grant-control", control_scope,
        "local-presence:fixture").ok());
    auto oversized_scope = scope;
    oversized_scope.target.assign(2049, 'x');
    assert(!approvals.RegisterApproval("grant-oversized", oversized_scope,
        "local-presence:fixture").ok());
    assert(presence_verifier.verification_count == 3);

    auto wrong_scope = scope;
    wrong_scope.target = "logical:system";
    auto mismatch = approvals.ConsumeApproval("grant-1", wrong_scope);
    assert(!mismatch.ok());
    assert(mismatch.error().code == ErrorCode::kPolicyDenied);

    authorization_clock.now = 999;
    auto clock_rollback = approvals.ConsumeApproval("grant-1", scope);
    assert(!clock_rollback.ok());
    assert(clock_rollback.error().code == ErrorCode::kAuthorizationExpired);
    authorization_clock.now = 1000;

    assert(approvals.ConsumeApproval("grant-1", scope).ok());
    auto replay = approvals.ConsumeApproval("grant-1", scope);
    assert(!replay.ok());

    auto expiring_scope = scope;
    expiring_scope.expires_at_monotonic_seconds = 1120;
    assert(approvals.RegisterApproval("grant-expired", expiring_scope,
        "local-presence:fixture").ok());
    authorization_clock.now = 1120;
    auto expired = approvals.ConsumeApproval("grant-expired", expiring_scope);
    authorization_clock.now = 1000;
    assert(!expired.ok());
    assert(expired.error().code == ErrorCode::kAuthorizationExpired);

    // Host-only coordinator integration test. The mock bridge performs no I/O.
    CapabilityRegistry coordinator_capabilities;
    assert(coordinator_capabilities.Register(Capability{
        "partition.metadata.read", CapabilityStatus::kSupportedTested,
        "mock-bridge", "fixture-capability", "", 1}).ok());
    OperationStateMachine coordinator_states;
    adamz::security::PolicyEngine coordinator_policy;
    MockUserPresenceVerifier coordinator_presence_verifier;
    FixedMonotonicClock coordinator_authorization_clock;
    adamz::security::AuthorizationRegistry coordinator_approvals(
        coordinator_presence_verifier, coordinator_authorization_clock);
    MockRecoveryBridge mock_bridge;
    adamz::recovery::GuardedRecoveryBridge guarded_bridge(mock_bridge);
    MockReadinessGate readiness_gate;
    MemoryAuditSink audit_sink;
    FixedAuditClock audit_clock;
    adamz::security::SecurityAuditLog audit_log(audit_sink, audit_clock);
    adamz::core::OperationCoordinator coordinator(
        coordinator_capabilities, coordinator_states, coordinator_policy,
        coordinator_approvals, audit_log, readiness_gate, guarded_bridge);

    adamz::core::OperationRequest coordinator_request{};
    coordinator_request.operation_id = "op-coordinator";
    coordinator_request.caller_id = "ui.inspect";
    coordinator_request.required_capability = "partition.metadata.read";
    coordinator_request.operation_type = "inspect";
    coordinator_request.logical_target = "cache";
    coordinator_request.parameters_fingerprint = "sha256-inspect-params";
    coordinator_request.risk = adamz::security::RiskLevel::kReadOnly;
    // A denied fresh readiness check must happen before approval consumption
    // and before any Recovery Bridge submission.
    adamz::security::ApprovalScope protected_scope{
        "ui.inspect", "wipe", "cache", "sha256:protected", 1100};
    assert(coordinator_approvals.RegisterApproval(
        "grant-readiness-denied", protected_scope, "local-presence:fixture").ok());
    auto protected_request = coordinator_request;
    protected_request.operation_id = "op-readiness-denied";
    protected_request.operation_type = "wipe";
    protected_request.parameters_fingerprint = "sha256:protected";
    protected_request.risk = adamz::security::RiskLevel::kCritical;
    protected_request.approval_reference = "grant-readiness-denied";
    readiness_gate.allowed = false;
    const int submissions_before_denial = mock_bridge.submit_count;
    auto denied = coordinator.Submit(protected_request);
    assert(!denied.ok());
    assert(mock_bridge.submit_count == submissions_before_denial);
    assert(audit_sink.events.back().action == "operation.deny");
    assert(audit_sink.events.back().decision == "deny");
    assert(coordinator_approvals.ConsumeApproval(
        "grant-readiness-denied", protected_scope).ok());
    readiness_gate.allowed = true;

    // A caller cannot relabel a destructive operation as read-only.
    auto forged_read_only = coordinator_request;
    forged_read_only.operation_id = "op-forged-read-only";
    forged_read_only.operation_type = "wipe";
    forged_read_only.risk = adamz::security::RiskLevel::kReadOnly;
    const int submissions_before_forged = mock_bridge.submit_count;
    assert(!coordinator.Submit(forged_read_only).ok());
    assert(readiness_gate.observed_risk == adamz::security::RiskLevel::kCritical);
    assert(mock_bridge.submit_count == submissions_before_forged);

    // Fresh discovery and bridge identity must agree exactly.
    readiness_gate.hardware_id = "different-hardware";
    auto mismatched_identity = coordinator_request;
    mismatched_identity.operation_id = "op-identity-mismatch";
    const int submissions_before_mismatch = mock_bridge.submit_count;
    assert(!coordinator.Submit(mismatched_identity).ok());
    assert(mock_bridge.submit_count == submissions_before_mismatch);
    readiness_gate.hardware_id = "fixture-hw-01";

    readiness_gate.allowed = true;
    coordinator_request.operation_id = "op-coordinator";
    coordinator_request.operation_type = "inspect";
    coordinator_request.risk = adamz::security::RiskLevel::kReadOnly;
    coordinator_request.approval_reference.clear();
    auto coordinated = coordinator.Submit(coordinator_request);
    assert(coordinated.ok());
    assert(coordinated.value().snapshot.state == OperationState::kRunning);
    assert(coordinated.value().bridge_result.accepted);
    assert(audit_sink.events.size() >= 2);
    const auto audit_count_after_success = audit_sink.events.size();
    assert(audit_sink.events[audit_count_after_success - 2].action == "operation.request");
    assert(audit_sink.events[audit_count_after_success - 2].decision == "pending");
    assert(audit_sink.events.back().action == "operation.submit");
    assert(audit_sink.events.back().decision == "allow");

    // If the authorization decision cannot be durably recorded, the
    // coordinator must fail closed before invoking the recovery bridge.
    audit_sink.fail_action = "operation.submit";
    auto audit_denied_request = coordinator_request;
    audit_denied_request.operation_id = "op-audit-failure";
    const int submissions_before_audit_failure = mock_bridge.submit_count;
    auto audit_denied = coordinator.Submit(audit_denied_request);
    assert(!audit_denied.ok());
    assert(audit_denied.error().code == ErrorCode::kIoFailure);
    assert(mock_bridge.submit_count == submissions_before_audit_failure);
    assert(coordinator_states.Get("op-audit-failure").value().state ==
           OperationState::kFailed);
    audit_sink.fail_action.clear();

    // Exceptions before bridge submission fail closed and never invoke the bridge.
    readiness_gate.throw_on_check = true;
    auto readiness_exception_request = coordinator_request;
    readiness_exception_request.operation_id = "op-readiness-exception";
    const int submissions_before_readiness_exception = mock_bridge.submit_count;
    auto readiness_exception = coordinator.Submit(readiness_exception_request);
    assert(!readiness_exception.ok());
    assert(mock_bridge.submit_count == submissions_before_readiness_exception);
    assert(coordinator_states.Get("op-readiness-exception").value().state ==
           OperationState::kFailed);
    assert(audit_sink.events.back().action == "operation.deny");
    assert(audit_sink.events.back().decision == "deny");
    readiness_gate.throw_on_check = false;

    // Once the bridge call begins, a thrown exception has an unknown outcome.
    // The state must demand recovery rather than claim the operation failed.
    mock_bridge.throw_on_submit = true;
    auto submit_exception_request = coordinator_request;
    submit_exception_request.operation_id = "op-submit-exception";
    auto submit_exception = coordinator.Submit(submit_exception_request);
    assert(!submit_exception.ok());
    assert(submit_exception.error().code == ErrorCode::kIoFailure);
    assert(coordinator_states.Get("op-submit-exception").value().state ==
           OperationState::kRecoveryRequired);
    assert(audit_sink.events.back().action == "operation.outcome");
    assert(audit_sink.events.back().decision == "unknown");
    mock_bridge.throw_on_submit = false;

    mock_bridge.return_submit_error = true;
    auto submit_error_request = coordinator_request;
    submit_error_request.operation_id = "op-submit-error";
    auto submit_error = coordinator.Submit(submit_error_request);
    assert(!submit_error.ok());
    assert(coordinator_states.Get("op-submit-error").value().state ==
           OperationState::kRecoveryRequired);
    mock_bridge.return_submit_error = false;

    mock_bridge.mismatch_submit_id = true;
    auto submit_mismatch_request = coordinator_request;
    submit_mismatch_request.operation_id = "op-submit-mismatch";
    auto submit_mismatch = coordinator.Submit(submit_mismatch_request);
    assert(!submit_mismatch.ok());
    assert(submit_mismatch.error().code == ErrorCode::kIntegrityFailure);
    assert(coordinator_states.Get("op-submit-mismatch").value().state ==
           OperationState::kRecoveryRequired);
    mock_bridge.mismatch_submit_id = false;

    adamz::core::OperationMonitor monitor(coordinator_states, guarded_bridge);

    // A progress exception must not leave a running operation looking healthy.
    mock_bridge.submitted_id = "op-progress-exception";
    auto progress_exception_request = coordinator_request;
    progress_exception_request.operation_id = "op-progress-exception";
    assert(coordinator.Submit(progress_exception_request).ok());
    mock_bridge.throw_on_progress = true;
    auto progress_exception = monitor.Poll("op-progress-exception");
    assert(!progress_exception.ok());
    assert(coordinator_states.Get("op-progress-exception").value().state ==
           OperationState::kRecoveryRequired);
    mock_bridge.throw_on_progress = false;

    // A returned progress error or mismatched operation identity is also an
    // untrusted outcome and must require recovery rather than leave "running".
    mock_bridge.submitted_id = "op-progress-error";
    auto progress_error_request = coordinator_request;
    progress_error_request.operation_id = "op-progress-error";
    assert(coordinator.Submit(progress_error_request).ok());
    mock_bridge.return_progress_error = true;
    auto progress_error = monitor.Poll("op-progress-error");
    assert(!progress_error.ok());
    assert(coordinator_states.Get("op-progress-error").value().state ==
           OperationState::kRecoveryRequired);
    mock_bridge.return_progress_error = false;

    mock_bridge.submitted_id = "op-progress-mismatch";
    auto progress_mismatch_request = coordinator_request;
    progress_mismatch_request.operation_id = "op-progress-mismatch";
    assert(coordinator.Submit(progress_mismatch_request).ok());
    mock_bridge.mismatch_progress_id = true;
    auto progress_mismatch = monitor.Poll("op-progress-mismatch");
    assert(!progress_mismatch.ok());
    assert(progress_mismatch.error().code == ErrorCode::kIntegrityFailure);
    assert(coordinator_states.Get("op-progress-mismatch").value().state ==
           OperationState::kRecoveryRequired);
    mock_bridge.mismatch_progress_id = false;

    mock_bridge.submitted_id = "op-progress-invalid-outcome";
    auto invalid_outcome_request = coordinator_request;
    invalid_outcome_request.operation_id = "op-progress-invalid-outcome";
    assert(coordinator.Submit(invalid_outcome_request).ok());
    mock_bridge.invalid_progress_outcome = true;
    auto invalid_outcome = monitor.Poll("op-progress-invalid-outcome");
    assert(!invalid_outcome.ok());
    assert(invalid_outcome.error().code == ErrorCode::kIntegrityFailure);
    assert(coordinator_states.Get("op-progress-invalid-outcome").value().state ==
           OperationState::kRecoveryRequired);
    mock_bridge.invalid_progress_outcome = false;

    // Completion verification exceptions must never mark an operation successful.
    mock_bridge.submitted_id = "op-verify-exception";
    auto verify_exception_request = coordinator_request;
    verify_exception_request.operation_id = "op-verify-exception";
    assert(coordinator.Submit(verify_exception_request).ok());
    mock_bridge.progress_completed = 1;
    mock_bridge.progress_outcome = adamz::recovery::OperationOutcome::kSucceeded;
    mock_bridge.throw_on_verify = true;
    auto verify_exception = monitor.Poll("op-verify-exception");
    assert(!verify_exception.ok());
    assert(coordinator_states.Get("op-verify-exception").value().state ==
           OperationState::kRecoveryRequired);
    mock_bridge.throw_on_verify = false;

    // A negative verification result is not proof that the operation failed.
    mock_bridge.submitted_id = "op-verify-false";
    auto verify_false_request = coordinator_request;
    verify_false_request.operation_id = "op-verify-false";
    assert(coordinator.Submit(verify_false_request).ok());
    mock_bridge.progress_completed = 1;
    mock_bridge.progress_outcome = adamz::recovery::OperationOutcome::kSucceeded;
    mock_bridge.verification_passes = false;
    auto verify_false = monitor.Poll("op-verify-false");
    assert(verify_false.ok());
    assert(verify_false.value().operation.state == OperationState::kRecoveryRequired);
    mock_bridge.verification_passes = true;

    mock_bridge.submitted_id = "op-coordinator";
    mock_bridge.progress_completed = 0;
    mock_bridge.progress_outcome = adamz::recovery::OperationOutcome::kInProgress;
    auto in_progress = monitor.Poll("op-coordinator");
    assert(in_progress.ok());
    assert(!in_progress.value().terminal);
    assert(in_progress.value().percent == 0);

    mock_bridge.progress_completed = 1;
    mock_bridge.progress_outcome = adamz::recovery::OperationOutcome::kSucceeded;
    auto completed = monitor.Poll("op-coordinator");
    assert(completed.ok());
    assert(completed.value().terminal);
    assert(completed.value().percent == 100);
    assert(completed.value().operation.state == OperationState::kSucceeded);

    // Cancellation is acknowledged as a request, not treated as completion.
    mock_bridge.submitted_id = "op-cancel";
    coordinator_request.operation_id = "op-cancel";
    auto cancel_submission = coordinator.Submit(coordinator_request);
    assert(cancel_submission.ok());
    mock_bridge.progress_completed = 0;
    mock_bridge.progress_outcome = adamz::recovery::OperationOutcome::kInProgress;
    mock_bridge.throw_on_cancel = true;
    auto cancel_exception = monitor.RequestCancellation("op-cancel");
    assert(!cancel_exception.ok() && cancel_exception.error().code == ErrorCode::kIoFailure);
    assert(coordinator_states.Get("op-cancel").value().state == OperationState::kRunning);
    mock_bridge.throw_on_cancel = false;
    auto cancel_requested = monitor.RequestCancellation("op-cancel");
    assert(cancel_requested.ok() && cancel_requested.value());
    assert(mock_bridge.cancellation_requested);
    assert(coordinator_states.Get("op-cancel").value().state ==
           OperationState::kRunning);

    mock_bridge.progress_outcome = adamz::recovery::OperationOutcome::kCancelled;
    auto cancelled = monitor.Poll("op-cancel");
    assert(cancelled.ok());
    assert(cancelled.value().terminal);
    assert(cancelled.value().operation.state == OperationState::kCancelled);

    std::cout << "Adamz Core, authorization, coordinator and monitor tests passed.\\n";
    return 0;
}
