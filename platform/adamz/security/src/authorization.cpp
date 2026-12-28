#include "adamz/security/authorization.h"

namespace adamz::security {
namespace {
core::Error MakeError(core::ErrorCode code, const char* message) {
    return core::Error{code, message, "", false, false};
}
}  // namespace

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
    bool trusted_user_presence_verified) {
    if (reference.empty() || scope.caller_id.empty() ||
        scope.operation_type.empty() || scope.target.empty() ||
        scope.parameters_fingerprint.empty() || scope.expires_at_unix_seconds == 0) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kInvalidArgument,
                      "Approval reference and complete scope are required."));
    }
    if (!trusted_user_presence_verified) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kPolicyDenied,
                      "Trusted local user-presence evidence is required."));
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
    const ApprovalScope& requested_scope,
    std::uint64_t now_unix_seconds) {
    if (reference.empty()) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kAuthorizationRequired,
                      "Approval reference is required."));
    }

    std::lock_guard<std::mutex> lock(mutex_);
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
    if (now_unix_seconds >= grant.scope.expires_at_unix_seconds) {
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
