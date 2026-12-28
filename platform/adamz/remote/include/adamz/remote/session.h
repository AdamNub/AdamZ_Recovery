#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "adamz/core/types.h"

namespace adamz::remote {

struct SessionScope {
    std::vector<std::string> allowed_operations;
    std::uint64_t expires_at_unix_seconds{0};
    bool destructive_operations_allowed{false};
};

struct RemoteSession {
    std::string session_id;
    std::string peer_identity;
    SessionScope scope;
    bool authenticated{false};
};

class IRemoteSessionService {
public:
    virtual ~IRemoteSessionService() = default;
    virtual core::Result<RemoteSession> Pair(
        const std::string& pairing_challenge) = 0;
    virtual core::Result<RemoteSession> RequestSession(
        const std::string& peer_identity, const SessionScope& scope) = 0;
    virtual core::Result<bool> Revoke(const std::string& session_id) = 0;
};

// This is an interface only. Authentication, transport encryption, replay
// protection, local approval and audit are required before implementation.
}  // namespace adamz::remote
