#pragma once

#include <string>
#include <vector>

#include "adamz/core/types.h"

namespace adamz::network {

struct NetworkCapability {
    std::string transport_id;
    bool available{false};
    bool requires_user_configuration{true};
};

struct NetworkSession {
    std::string session_id;
    std::string provider_id;
    bool connected{false};
};

class INetworkProvider {
public:
    virtual ~INetworkProvider() = default;
    virtual std::vector<NetworkCapability> Capabilities() const = 0;
    virtual core::Result<NetworkSession> Connect(
        const std::string& profile_reference) = 0;
    virtual core::Result<bool> Disconnect(
        const std::string& session_id) = 0;
};

// Network is optional. Core recovery workflows must not depend on this API.
}  // namespace adamz::network
