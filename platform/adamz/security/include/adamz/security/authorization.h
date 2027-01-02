#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <mutex>
#include <set>
#include <string>

#include "adamz/core/types.h"

namespace adamz::security {

struct ApprovalScope {
    std::string caller_id;
    std::string operation_type;
    std::string target;
    std::string parameters_fingerprint;
    std::uint64_t expires_at_monotonic_seconds{0};
};

struct ApprovalGrant {
    std::string reference;
    ApprovalScope scope;
    std::uint64_t registered_at_monotonic_seconds{0};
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
        std::uint64_t now_monotonic_seconds) = 0;
};

class ITrustedMonotonicClock {
public:
    virtual ~ITrustedMonotonicClock() = default;
    virtual std::uint64_t NowSeconds() const = 0;
};

class AuthorizationRegistry {
public:
    // Keep approvals short-lived so a stale confirmation cannot authorize a
    // later operation after the user has left the confirmation context.
    static constexpr std::uint64_t kMaximumApprovalLifetimeSeconds = 120;
    static constexpr std::size_t kMaximumApprovalReferences = 4096;
    AuthorizationRegistry(ITrustedUserPresenceVerifier& verifier,
                          const ITrustedMonotonicClock& clock);

    // Approval can only be registered after the trusted verifier accepts
    // a scope-bound, one-time local user-presence evidence reference.
    core::Result<bool> RegisterApproval(
        const std::string& reference,
        const ApprovalScope& scope,
        const std::string& evidence_reference);

    // Matching grants are single-use and bound to the exact operation scope.
    core::Result<bool> ConsumeApproval(
        const std::string& reference,
        const ApprovalScope& requested_scope);

    bool Revoke(const std::string& reference);

private:
    static bool SameScope(const ApprovalScope& a, const ApprovalScope& b);
    ITrustedUserPresenceVerifier& verifier_;
    const ITrustedMonotonicClock& clock_;
    mutable std::mutex mutex_;
    std::map<std::string, ApprovalGrant> grants_;
    std::set<std::string> pending_references_;
    std::set<std::string> revoked_references_;
};

}  // namespace adamz::security
