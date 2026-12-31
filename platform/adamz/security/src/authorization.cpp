#include "adamz/security/authorization.h"

namespace adamz::security {
namespace {
core::Error MakeError(core::ErrorCode code, const char* message) {
    return core::Error{code, message, "", false, false};
}
}  // namespace

AuthorizationRegistry::AuthorizationRegistry(
    ITrustedUserPresenceVerifier& verifier, const ITrustedMonotonicClock& clock)
    : verifier_(verifier), clock_(clock) {}

bool AuthorizationRegistry::SameScope(
    const ApprovalScope& a, const ApprovalScope& b) {
    return a.caller_id == b.caller_id &&
           a.operation_type == b.operation_type &&
           a.target == b.target &&
           a.parameters_fingerprint == b.parameters_fingerprint;
}

core::Result<bool> AuthorizationRegistry::RegisterApproval(
    const std::string& reference,
    const ApprovalScope& scope,
    const std::string& evidence_reference) {
    std::uint64_t now_monotonic_seconds = 0;
    try { now_monotonic_seconds = clock_.NowSeconds(); }
    catch (...) { return core::Result<bool>::Failure(
        MakeError(core::ErrorCode::kInternalError, "Trusted monotonic clock failed.")); }
    if (reference.empty() || reference.size() > 128 ||
        scope.caller_id.empty() || scope.operation_type.empty() ||
        scope.target.empty() || scope.parameters_fingerprint.empty() ||
        scope.expires_at_monotonic_seconds == 0 || now_monotonic_seconds == 0 ||
        now_monotonic_seconds >= scope.expires_at_monotonic_seconds ||
        evidence_reference.empty() || evidence_reference.size() > 192) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kInvalidArgument,
                      "Approval reference, live expiry, scope and trusted evidence are required."));
    }

    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (grants_.find(reference) != grants_.end()) {
            return core::Result<bool>::Failure(
                MakeError(core::ErrorCode::kInvalidArgument,
                          "Approval reference already exists."));
        }
    }

    // Verify outside the registry lock: platform authentication may block.
    // The verifier contract requires evidence to be one-time and scope-bound.
    core::Result<bool> verified = core::Result<bool>::Failure(
        MakeError(core::ErrorCode::kInternalError, "Trusted presence verification failed."));
    try { verified = verifier_.VerifyAndConsume(scope, evidence_reference,
                                                 now_monotonic_seconds); }
    catch (...) { return core::Result<bool>::Failure(
        MakeError(core::ErrorCode::kInternalError, "Trusted presence verifier failed.")); }
    if (!verified.ok() || !verified.value()) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kPolicyDenied,
                      "Trusted local user-presence verification failed."));
    }

    std::lock_guard<std::mutex> lock(mutex_);
    if (grants_.find(reference) != grants_.end()) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kInvalidArgument,
                      "Approval reference already exists."));
    }
    grants_.emplace(reference, ApprovalGrant{reference, scope, false});
    return core::Result<bool>::Success(true);
}

core::Result<bool> AuthorizationRegistry::ConsumeApproval(
    const std::string& reference,
    const ApprovalScope& requested_scope) {
    if (reference.empty()) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kAuthorizationRequired,
                      "Approval reference and trusted current time are required."));
    }

    std::lock_guard<std::mutex> lock(mutex_);
    std::uint64_t now_monotonic_seconds = 0;
    try { now_monotonic_seconds = clock_.NowSeconds(); }
    catch (...) { return core::Result<bool>::Failure(
        MakeError(core::ErrorCode::kInternalError, "Trusted monotonic clock failed.")); }
    if (now_monotonic_seconds == 0) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kAuthorizationRequired,
                      "Approval reference and trusted current time are required."));
    }
    const auto found = grants_.find(reference);
    if (found == grants_.end()) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kAuthorizationRequired,
                      "Approval reference is unknown or revoked."));
    }
    auto& grant = found->second;
    if (grant.consumed) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kAuthorizationRequired,
                      "Approval has already been consumed."));
    }
    if (now_monotonic_seconds >= grant.scope.expires_at_monotonic_seconds) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kAuthorizationExpired,
                      "Approval has expired."));
    }
    if (!SameScope(grant.scope, requested_scope)) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kPolicyDenied,
                      "Approval scope does not match this exact operation."));
    }
    grant.consumed = true;
    return core::Result<bool>::Success(true);
}

bool AuthorizationRegistry::Revoke(const std::string& reference) {
    std::lock_guard<std::mutex> lock(mutex_);
    return grants_.erase(reference) == 1;
}

}  // namespace adamz::security
