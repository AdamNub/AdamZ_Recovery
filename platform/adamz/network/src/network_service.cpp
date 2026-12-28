#include "adamz/network/network_service.h"

#include <algorithm>
#include <utility>

namespace adamz::network {
namespace {

core::Error Error(core::ErrorCode code, const std::string& message) {
    return {code, message, "network-service", false, false};
}

bool SafeIdentifier(const std::string& value) {
    if (value.empty() || value.size() > 96) return false;
    return std::all_of(value.begin(), value.end(), [](unsigned char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
               (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.';
    });
}

}  // namespace

core::Result<bool> NetworkService::RegisterProvider(
    const ProviderDescriptor& descriptor) {
    if (!SafeIdentifier(descriptor.provider_id) || descriptor.provider == nullptr) {
        return core::Result<bool>::Failure(
            Error(core::ErrorCode::kInvalidArgument, "Provider ID or implementation is invalid"));
    }
    std::lock_guard<std::mutex> lock(mutex_);
    if (providers_.find(descriptor.provider_id) != providers_.end()) {
        return core::Result<bool>::Failure(
            Error(core::ErrorCode::kInvalidArgument, "Provider ID is already registered"));
    }
    providers_.emplace(descriptor.provider_id, descriptor.provider);
    return core::Result<bool>::Success(true);
}

core::Result<std::vector<NetworkCapability>> NetworkService::Capabilities() const {
    std::vector<std::pair<std::string, INetworkProvider*>> providers;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        for (const auto& item : providers_) providers.push_back(item);
    }

    std::vector<NetworkCapability> combined;
    for (const auto& item : providers) {
        auto capabilities = item.second->Capabilities();
        for (auto capability : capabilities) {
            if (!SafeIdentifier(capability.transport_id)) {
                return core::Result<std::vector<NetworkCapability>>::Failure(
                    Error(core::ErrorCode::kInvalidArgument,
                          "Provider returned an invalid transport identifier"));
            }
            capability.transport_id = item.first + ":" + capability.transport_id;
            combined.push_back(std::move(capability));
        }
    }
    return core::Result<std::vector<NetworkCapability>>::Success(std::move(combined));
}

core::Result<NetworkSession> NetworkService::Connect(
    const std::string& provider_id,
    const std::string& opaque_profile_reference) {
    if (!SafeIdentifier(provider_id) || opaque_profile_reference.empty() ||
        opaque_profile_reference.size() > 512) {
        return core::Result<NetworkSession>::Failure(
            Error(core::ErrorCode::kInvalidArgument, "Provider or opaque profile reference is invalid"));
    }

    INetworkProvider* provider = nullptr;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        const auto found = providers_.find(provider_id);
        if (found == providers_.end()) {
            return core::Result<NetworkSession>::Failure(
                Error(core::ErrorCode::kUnsupportedCapability, "Network provider is not registered"));
        }
        provider = found->second;
    }

    auto connected = provider->Connect(opaque_profile_reference);
    if (!connected.ok()) {
        return core::Result<NetworkSession>::Failure(connected.error());
    }
    const auto session = connected.value();
    if (session.session_id.empty() || session.session_id.size() > 128 ||
        session.provider_id != provider_id || !session.connected) {
        return core::Result<NetworkSession>::Failure(
            Error(core::ErrorCode::kPreconditionFailed,
                  "Provider returned an invalid or disconnected session"));
    }

    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (sessions_.find(session.session_id) != sessions_.end()) {
            return core::Result<NetworkSession>::Failure(
                Error(core::ErrorCode::kInvalidArgument, "Provider returned a duplicate session ID"));
        }
        sessions_.emplace(session.session_id, ActiveSession{provider_id, session});
    }
    return core::Result<NetworkSession>::Success(session);
}

core::Result<bool> NetworkService::Disconnect(const std::string& session_id) {
    if (session_id.empty() || session_id.size() > 128) {
        return core::Result<bool>::Failure(
            Error(core::ErrorCode::kInvalidArgument, "Session ID is invalid"));
    }

    ActiveSession active;
    INetworkProvider* provider = nullptr;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        const auto found = sessions_.find(session_id);
        if (found == sessions_.end()) {
            return core::Result<bool>::Failure(
                Error(core::ErrorCode::kTargetNotFound, "Network session is not managed by this service"));
        }
        active = found->second;
        const auto provider_it = providers_.find(active.provider_id);
        if (provider_it == providers_.end()) {
            return core::Result<bool>::Failure(
                Error(core::ErrorCode::kPreconditionFailed, "Session provider is no longer registered"));
        }
        provider = provider_it->second;
    }

    auto disconnected = provider->Disconnect(session_id);
    if (!disconnected.ok()) return core::Result<bool>::Failure(disconnected.error());
    if (!disconnected.value()) {
        return core::Result<bool>::Failure(
            Error(core::ErrorCode::kIoFailure, "Provider did not confirm session disconnection"));
    }

    {
        std::lock_guard<std::mutex> lock(mutex_);
        sessions_.erase(session_id);
    }
    return core::Result<bool>::Success(true);
}

NetworkServiceSnapshot NetworkService::Snapshot() const {
    NetworkServiceSnapshot snapshot;
    auto capabilities = Capabilities();
    if (capabilities.ok()) snapshot.capabilities = capabilities.value();
    std::lock_guard<std::mutex> lock(mutex_);
    for (const auto& item : sessions_) snapshot.sessions.push_back(item.second.session);
    return snapshot;
}

}  // namespace adamz::network
