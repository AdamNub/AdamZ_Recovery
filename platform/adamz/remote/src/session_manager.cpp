#include "adamz/remote/session_manager.h"

#include <algorithm>
#include <cctype>
#include <iterator>

namespace adamz::remote {
namespace {
core::Error MakeError(core::ErrorCode code, const std::string& message) {
    return {code, message, "remote-session", false, false};
}
constexpr std::uint64_t kMaximumSessionLifetimeSeconds = 3600;
}

RemoteSessionManager::RemoteSessionManager(
    IRemotePairingAuthenticator& authenticator, IRemoteLocalConsent& consent,
    const IRemoteClock& clock)
    : authenticator_(authenticator), consent_(consent), clock_(clock) {}

bool RemoteSessionManager::SafeToken(const std::string& value, std::size_t max_bytes) {
    if (value.empty() || value.size() > max_bytes) return false;
    for (unsigned char c : value) {
        if (!(std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == ':'))
            return false;
    }
    return true;
}

bool RemoteSessionManager::AllowedOperation(const std::string& operation) {
    static const char* const kAllowed[] = {
        "inspect", "get_status", "list_files", "read_file",
        "download_log", "request_cancel"
    };
    return std::find_if(std::begin(kAllowed), std::end(kAllowed),
        [&operation](const char* candidate) { return operation == candidate; }) !=
        std::end(kAllowed);
}

bool RemoteSessionManager::ValidScope(const SessionScope& scope, std::uint64_t now) {
    if (scope.expires_at_unix_seconds <= now ||
        scope.expires_at_unix_seconds - now > kMaximumSessionLifetimeSeconds ||
        scope.allowed_operations.empty() || scope.allowed_operations.size() > 16)
        return false;
    for (const auto& operation : scope.allowed_operations)
        if (!AllowedOperation(operation)) return false;
    return true;
}

core::Result<RemoteSession> RemoteSessionManager::StoreSession(
    const std::string& peer_identity, const SessionScope& scope) {
    if (!SafeToken(peer_identity, 256) || !ValidScope(scope, clock_.NowUnixSeconds()))
        return core::Result<RemoteSession>::Failure(
            MakeError(core::ErrorCode::kInvalidArgument, "invalid peer or session scope"));
    std::lock_guard<std::mutex> lock(mutex_);
    const std::string id = "remote-" + std::to_string(next_session_id_++);
    RemoteSession session{id, peer_identity, scope, true};
    sessions_.emplace(id, session);
    return core::Result<RemoteSession>::Success(session);
}

core::Result<RemoteSession> RemoteSessionManager::Pair(
    const std::string& pairing_challenge) {
    if (!SafeToken(pairing_challenge, 512))
        return core::Result<RemoteSession>::Failure(
            MakeError(core::ErrorCode::kInvalidArgument, "invalid pairing challenge"));
    auto authenticated = authenticator_.AuthenticateChallenge(pairing_challenge);
    if (!authenticated.ok())
        return core::Result<RemoteSession>::Failure(authenticated.error());
    if (!SafeToken(authenticated.value().peer_identity, 256) ||
        !SafeToken(authenticated.value().evidence_reference, 512))
        return core::Result<RemoteSession>::Failure(
            MakeError(core::ErrorCode::kSignatureInvalid, "invalid peer authentication evidence"));
    auto approved = consent_.ApprovePairing(authenticated.value());
    if (!approved.ok()) return core::Result<RemoteSession>::Failure(approved.error());
    if (!approved.value())
        return core::Result<RemoteSession>::Failure(
            MakeError(core::ErrorCode::kAuthorizationRequired, "local pairing approval denied"));
    SessionScope scope{{"inspect", "get_status", "list_files", "download_log", "request_cancel"},
                       clock_.NowUnixSeconds() + 600, false};
    return StoreSession(authenticated.value().peer_identity, scope);
}

core::Result<RemoteSession> RemoteSessionManager::RequestSession(
    const std::string& peer_identity, const SessionScope& scope) {
    if (!SafeToken(peer_identity, 256) || !ValidScope(scope, clock_.NowUnixSeconds()))
        return core::Result<RemoteSession>::Failure(
            MakeError(core::ErrorCode::kInvalidArgument, "invalid peer or requested scope"));
    if (scope.destructive_operations_allowed)
        return core::Result<RemoteSession>::Failure(
            MakeError(core::ErrorCode::kPolicyDenied,
                      "remote sessions cannot grant standing destructive authority"));
    auto approved = consent_.ApproveScope(peer_identity, scope);
    if (!approved.ok()) return core::Result<RemoteSession>::Failure(approved.error());
    if (!approved.value())
        return core::Result<RemoteSession>::Failure(
            MakeError(core::ErrorCode::kAuthorizationRequired, "local scope approval denied"));
    return StoreSession(peer_identity, scope);
}

core::Result<bool> RemoteSessionManager::Revoke(const std::string& session_id) {
    if (!SafeToken(session_id, 128))
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kInvalidArgument, "invalid session ID"));
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = sessions_.find(session_id);
    if (it == sessions_.end())
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kTargetNotFound, "session not found"));
    sessions_.erase(it);
    return core::Result<bool>::Success(true);
}

core::Result<RemoteCommandDecision> RemoteSessionManager::AuthorizeCommand(
    const std::string& session_id, const std::string& operation, bool destructive) {
    if (!SafeToken(session_id, 128) || !AllowedOperation(operation))
        return core::Result<RemoteCommandDecision>::Failure(
            MakeError(core::ErrorCode::kInvalidArgument, "invalid session or operation"));
    RemoteSession session;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        auto it = sessions_.find(session_id);
        if (it == sessions_.end())
            return core::Result<RemoteCommandDecision>::Failure(
                MakeError(core::ErrorCode::kAuthorizationRequired, "unknown or revoked session"));
        session = it->second;
        if (session.scope.expires_at_unix_seconds <= clock_.NowUnixSeconds()) {
            sessions_.erase(it);
            return core::Result<RemoteCommandDecision>::Failure(
                MakeError(core::ErrorCode::kAuthorizationExpired, "remote session expired"));
        }
    }
    if (std::find(session.scope.allowed_operations.begin(),
                  session.scope.allowed_operations.end(), operation) ==
        session.scope.allowed_operations.end())
        return core::Result<RemoteCommandDecision>::Success(
            {false, session_id, session.peer_identity, "operation_outside_session_scope"});
    if (destructive) {
        auto approved = consent_.ApproveCommand(session.peer_identity, operation, true);
        if (!approved.ok()) return core::Result<RemoteCommandDecision>::Failure(approved.error());
        if (!approved.value())
            return core::Result<RemoteCommandDecision>::Success(
                {false, session_id, session.peer_identity, "local_destructive_approval_denied"});
    }
    // Revalidate after interactive consent so a concurrently revoked or
    // expired session cannot authorize a stale command.
    {
        std::lock_guard<std::mutex> lock(mutex_);
        auto current = sessions_.find(session_id);
        if (current == sessions_.end() ||
            current->second.scope.expires_at_unix_seconds <= clock_.NowUnixSeconds())
            return core::Result<RemoteCommandDecision>::Failure(
                MakeError(core::ErrorCode::kAuthorizationExpired,
                          "session revoked or expired during authorization"));
    }
    return core::Result<RemoteCommandDecision>::Success(
        {true, session_id, session.peer_identity, "session_scope_accepted"});
}

std::size_t RemoteSessionManager::ActiveSessionCount() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return sessions_.size();
}
}  // namespace adamz::remote
