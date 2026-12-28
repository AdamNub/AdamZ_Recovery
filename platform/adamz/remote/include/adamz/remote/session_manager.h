#pragma once

#include <cstdint>
#include <map>
#include <mutex>
#include <string>

#include "adamz/remote/session.h"

namespace adamz::remote {

struct AuthenticatedPeer {
    std::string peer_identity;
    std::string evidence_reference;
};

class IRemotePairingAuthenticator {
public:
    virtual ~IRemotePairingAuthenticator() = default;
    virtual core::Result<AuthenticatedPeer> AuthenticateChallenge(
        const std::string& challenge) = 0;
};

class IRemoteLocalConsent {
public:
    virtual ~IRemoteLocalConsent() = default;
    virtual core::Result<bool> ApprovePairing(const AuthenticatedPeer& peer) = 0;
    virtual core::Result<bool> ApproveScope(const std::string& peer_identity,
                                            const SessionScope& scope) = 0;
    virtual core::Result<bool> ApproveCommand(const std::string& peer_identity,
                                              const std::string& operation,
                                              bool destructive) = 0;
};

class IRemoteClock {
public:
    virtual ~IRemoteClock() = default;
    virtual std::uint64_t NowUnixSeconds() const = 0;
};

struct RemoteCommandDecision {
    bool permitted{false};
    std::string session_id;
    std::string peer_identity;
    std::string reason;
};

// Session policy manager only. Pairing cryptography, transport encryption,
// durable audit and command transport are injected, separately qualified layers.
class RemoteSessionManager final : public IRemoteSessionService {
public:
    RemoteSessionManager(IRemotePairingAuthenticator& authenticator,
                         IRemoteLocalConsent& consent, const IRemoteClock& clock);

    core::Result<RemoteSession> Pair(
        const std::string& pairing_challenge) override;
    core::Result<RemoteSession> RequestSession(
        const std::string& peer_identity, const SessionScope& scope) override;
    core::Result<bool> Revoke(const std::string& session_id) override;

    core::Result<RemoteCommandDecision> AuthorizeCommand(
        const std::string& session_id, const std::string& operation,
        bool destructive);
    std::size_t ActiveSessionCount() const;

private:
    static bool SafeToken(const std::string& value, std::size_t max_bytes);
    static bool ValidScope(const SessionScope& scope, std::uint64_t now);
    static bool AllowedOperation(const std::string& operation);
    core::Result<RemoteSession> StoreSession(const std::string& peer_identity,
                                             const SessionScope& scope);

    IRemotePairingAuthenticator& authenticator_;
    IRemoteLocalConsent& consent_;
    const IRemoteClock& clock_;
    mutable std::mutex mutex_;
    std::map<std::string, RemoteSession> sessions_;
    std::uint64_t next_session_id_{1};
};

}  // namespace adamz::remote
