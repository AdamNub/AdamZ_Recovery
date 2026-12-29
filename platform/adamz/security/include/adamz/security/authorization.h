#pragma once

#include <cstdint>
#include <map>
#include <mutex>
#include <string>

#include "adamz/core/types.h"

namespace adamz::security {

struct ApprovalScope {
    std::string caller_id;
    std::string operation_type;
    std::string target;
    std::string parameters_fingerprint;
    std::uint64_t expires_at_unix_seconds{0};
};

struct ApprovalGrant {
    std::string reference;
    ApprovalScope scope;
    bool consumed{false};
};

// Implemented by the trusted recovery UI boundary. Evidence must be
// one-time, locally generated, bound to the displayed operation scope,
// and invalidated after verification. A UI boolean is never evidence.
class ITrustedUserPresenceVerifier {
public:
    virtual ~ITrustedUserPresenceVerifier() = default;
    virtual core::Result<bool> VerifyAndConsume(
        const ApprovalScope& scope,
        const std::string& evidence_reference,
        std::uint64_t now_unix_seconds) = 0;
};

class AuthorizationRegistry {
public:
    explicit AuthorizationRegistry(ITrustedUserPresenceVerifier& verifier);

    // Approval can only be registered after the trusted verifier accepts
    // a scope-bound, one-time local user-presence evidence reference.
    core::Result<bool> RegisterApproval(
        const std::string& reference,
        const ApprovalScope& scope,
        const std::string& evidence_reference,
        std::uint64_t now_unix_seconds);

    // Matching grants are single-use and bound to the exact operation scope.
    core::Result<bool> ConsumeApproval(
        const std::string& reference,
        const ApprovalScope& requested_scope,
        std::uint64_t now_unix_seconds);

    bool Revoke(const std::string& reference);

private:
    static bool SameScope(const ApprovalScope& a, const ApprovalScope& b);
    ITrustedUserPresenceVerifier& verifier_;
    mutable std::mutex mutex_;
    std::map<std::string, ApprovalGrant> grants_;
};

}  // namespace adamz::security
