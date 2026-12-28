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

class AuthorizationRegistry {
public:
    // The caller must obtain user-presence evidence from a trusted local UI
    // path. This class records that assertion; it does not authenticate a
    // human or generate cryptographic tokens.
    core::Result<bool> RegisterApproval(
        const std::string& reference,
        const ApprovalScope& scope,
        bool trusted_user_presence_verified);

    // Matching grants are single-use and bound to the exact operation scope.
    core::Result<bool> ConsumeApproval(
        const std::string& reference,
        const ApprovalScope& requested_scope,
        std::uint64_t now_unix_seconds);

    bool Revoke(const std::string& reference);

private:
    static bool SameScope(const ApprovalScope& a, const ApprovalScope& b);
    mutable std::mutex mutex_;
    std::map<std::string, ApprovalGrant> grants_;
};

}  // namespace adamz::security
