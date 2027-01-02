#include "adamz/security/authorization.h"

#include <set>

namespace adamz::security {
namespace {
core::Error MakeError(core::ErrorCode code, const char* message) {
    return core::Error{code, message, "", false, false};
}
bool SafeField(const std::string& value, std::size_t maximum) {
    if (value.empty() || value.size() > maximum) return false;
    for (unsigned char c : value) {
        if (c < 0x20 || c == 0x7f) return false;
    }
    return true;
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
    if (!SafeField(reference, 128) ||
        !SafeField(scope.caller_id, 96) ||
        !SafeField(scope.operation_type, 96) ||
        !SafeField(scope.target, 2048) ||
        !SafeField(scope.parameters_fingerprint, 192) ||
        scope.expires_at_monotonic_seconds == 0 || now_monotonic_seconds == 0 ||
        now_monotonic_seconds >= scope.expires_at_monotonic_seconds ||
        scope.expires_at_monotonic_seconds - now_monotonic_seconds >
            kMaximumApprovalLifetimeSeconds ||
        !SafeField(evidence_reference, 192)) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kInvalidArgument,
                      "Approval reference, live expiry, scope and trusted evidence are required."));
    }

    try {
        std::lock_guard<std::mutex> lock(mutex_);
        if (grants_.find(reference) != grants_.end() ||
            pending_references_.find(reference) != pending_references_.end() ||
            revoked_references_.find(reference) != revoked_references_.end()) {
            return core::Result<bool>::Failure(
                MakeError(core::ErrorCode::kInvalidArgument,
                          "Approval reference already exists, was revoked, or is being registered."));
        }
        if (grants_.size() + pending_references_.size() +
                revoked_references_.size() >= kMaximumApprovalReferences) {
            return core::Result<bool>::Failure(
                MakeError(core::ErrorCode::kResourceBusy,
                          "Authorization registry reached its bounded reference capacity."));
        }
        pending_references_.insert(reference);
    } catch (...) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kInternalError, "Approval reference reservation failed."));
    }

    const auto release_pending = [&]() {
        std::lock_guard<std::mutex> lock(mutex_);
        pending_references_.erase(reference);
    };
    core::Result<bool> verified = core::Result<bool>::Failure(
        MakeError(core::ErrorCode::kInternalError, "Trusted presence verification failed."));
    try {
        verified = verifier_.VerifyAndConsume(scope, evidence_reference,
                                               now_monotonic_seconds);
    } catch (...) {
        release_pending();
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kInternalError, "Trusted presence verifier failed."));
    }
    if (!verified.ok() || !verified.value()) {
        release_pending();
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kPolicyDenied,
                      "Trusted local user-presence verification failed."));
    }

    // Authentication may take time. Do not publish a grant whose expiry
    // elapsed while the trusted verifier was running. Store the post-verification
    // monotonic time so a clock rollback cannot extend the grant's lifetime.
    std::uint64_t verified_at = 0;
    try {
        verified_at = clock_.NowSeconds();
        if (verified_at == 0 || verified_at < now_monotonic_seconds ||
            verified_at >= scope.expires_at_monotonic_seconds) {
            release_pending();
            return core::Result<bool>::Failure(
                MakeError(core::ErrorCode::kAuthorizationExpired,
                          "Approval expired during trusted presence verification."));
        }
    } catch (...) {
        release_pending();
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kInternalError,
                      "Trusted monotonic clock failed after presence verification."));
    }

    std::lock_guard<std::mutex> lock(mutex_);
    pending_references_.erase(reference);
    if (revoked_references_.find(reference) != revoked_references_.end()) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kAuthorizationRequired,
                      "Approval registration was revoked while presence verification was pending."));
    }
    try {
        const auto inserted = grants_.emplace(reference, ApprovalGrant{reference, scope, verified_at, false});
        if (!inserted.second) {
            return core::Result<bool>::Failure(
                MakeError(core::ErrorCode::kInvalidArgument, "Approval reference already exists."));
        }
    } catch (...) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kInternalError, "Approval grant storage failed."));
    }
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
    if (now_monotonic_seconds < grant.registered_at_monotonic_seconds ||
        now_monotonic_seconds - grant.registered_at_monotonic_seconds >=
            kMaximumApprovalLifetimeSeconds ||
        now_monotonic_seconds >= grant.scope.expires_at_monotonic_seconds) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kAuthorizationExpired,
                      "Approval has expired or the trusted monotonic clock moved backwards."));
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
    if (reference.empty()) return false;
    try {
        std::lock_guard<std::mutex> lock(mutex_);
        const bool pending = pending_references_.find(reference) != pending_references_.end();
        const bool granted = grants_.find(reference) != grants_.end();
        if (!pending && !granted) return false;
        // Tombstone before removing a live grant so the same reference can
        // never be registered again after revoke or an in-flight verifier.
        if (!revoked_references_.insert(reference).second) return false;
        if (granted) grants_.erase(reference);
        return true;
    } catch (...) {
        return false;
    }
}

}  // namespace adamz::security
