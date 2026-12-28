#pragma once

#include <map>
#include <mutex>
#include <string>
#include <vector>

#include "adamz/network/provider.h"

namespace adamz::network {

struct ProviderDescriptor {
    std::string provider_id;
    INetworkProvider* provider{nullptr};
};

struct NetworkServiceSnapshot {
    std::vector<NetworkCapability> capabilities;
    std::vector<NetworkSession> sessions;
};

// In-memory orchestration only. Credentials and profile contents stay behind
// provider-owned opaque references; no secret material is accepted or returned.
class NetworkService final {
public:
    core::Result<bool> RegisterProvider(const ProviderDescriptor& descriptor);
    core::Result<std::vector<NetworkCapability>> Capabilities() const;
    core::Result<NetworkSession> Connect(
        const std::string& provider_id,
        const std::string& opaque_profile_reference);
    core::Result<bool> Disconnect(const std::string& session_id);
    NetworkServiceSnapshot Snapshot() const;

private:
    struct ActiveSession {
        std::string provider_id;
        NetworkSession session;
    };

    mutable std::mutex mutex_;
    std::map<std::string, INetworkProvider*> providers_;
    std::map<std::string, ActiveSession> sessions_;
};

}  // namespace adamz::network
