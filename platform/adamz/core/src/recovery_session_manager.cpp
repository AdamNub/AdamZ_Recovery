#include "adamz/core/recovery_session_manager.h"

#include <algorithm>

namespace adamz::core {
namespace {

Error MakeError(ErrorCode code, const std::string& message) {
    return {code, message, "recovery-session-manager", false, false};
}

bool IsSafeId(const std::string& id, std::size_t max_len) {
    if (id.empty() || id.size() > max_len || id == "." || id == "..") return false;
    return std::all_of(id.begin(), id.end(), [](unsigned char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
               (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.';
    });
}

}  // namespace

const char* SessionStateToString(RecoverySessionState state) noexcept {
    switch (state) {
        case RecoverySessionState::kActive: return "active";
        case RecoverySessionState::kShuttingDown: return "shutting_down";
        case RecoverySessionState::kCleanShutdown: return "clean_shutdown";
        case RecoverySessionState::kRecoveredFromCrash: return "recovered_from_crash";
    }
    return "unknown";
}

Result<bool> RecoverySessionManager::BeginSession(const std::string& session_id,
                                                  std::uint64_t started_at_unix_seconds,
                                                  bool previous_session_unclean) {
    if (!IsSafeId(session_id, 64) || started_at_unix_seconds == 0) {
        return Result<bool>::Failure(
            MakeError(ErrorCode::kInvalidArgument, "Session ID or timestamp is invalid"));
    }
    std::lock_guard<std::mutex> lock(mutex_);
    if (initialized_ && (info_.state == RecoverySessionState::kActive ||
                         info_.state == RecoverySessionState::kRecoveredFromCrash ||
                         info_.state == RecoverySessionState::kShuttingDown)) {
        return Result<bool>::Failure(
            MakeError(ErrorCode::kResourceBusy, "A recovery session is already active"));
    }
    initialized_ = true;
    next_seq_ = 1;
    info_ = {};
    info_.session_id = session_id;
    info_.state = previous_session_unclean ? RecoverySessionState::kRecoveredFromCrash
                                           : RecoverySessionState::kActive;
    info_.started_at_unix_seconds = started_at_unix_seconds;
    info_.previous_session_unclean = previous_session_unclean;
    return Result<bool>::Success(true);
}

Result<SessionOperationRecord> RecoverySessionManager::RecordOperation(
    const std::string& operation_id,
    const std::string& operation_type,
    const std::string& outcome,
    std::uint64_t timestamp_unix_seconds) {
    if (!IsSafeId(operation_id, 64) || !IsSafeId(operation_type, 48) ||
        !IsSafeId(outcome, 32) || timestamp_unix_seconds == 0) {
        return Result<SessionOperationRecord>::Failure(
            MakeError(ErrorCode::kInvalidArgument, "Session operation fields are invalid"));
    }
    std::lock_guard<std::mutex> lock(mutex_);
    if (!initialized_ || (info_.state != RecoverySessionState::kActive &&
                          info_.state != RecoverySessionState::kRecoveredFromCrash)) {
        return Result<SessionOperationRecord>::Failure(
            MakeError(ErrorCode::kInvalidStateTransition, "Session is not active"));
    }
    SessionOperationRecord rec{
        next_seq_++,
        operation_id,
        operation_type,
        outcome,
        timestamp_unix_seconds,
    };
    if (info_.operations.size() >= kMaxSessionOperations) {
        info_.operations.erase(info_.operations.begin());
    }
    info_.operations.push_back(rec);
    return Result<SessionOperationRecord>::Success(rec);
}

Result<bool> RecoverySessionManager::BeginShutdown() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!initialized_ || (info_.state != RecoverySessionState::kActive &&
                          info_.state != RecoverySessionState::kRecoveredFromCrash)) {
        return Result<bool>::Failure(
            MakeError(ErrorCode::kInvalidStateTransition, "Session is not active"));
    }
    info_.state = RecoverySessionState::kShuttingDown;
    return Result<bool>::Success(true);
}

Result<bool> RecoverySessionManager::FinishCleanShutdown(std::uint64_t ended_at_unix_seconds) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!initialized_ || info_.state != RecoverySessionState::kShuttingDown) {
        return Result<bool>::Failure(
            MakeError(ErrorCode::kInvalidStateTransition, "Shutdown was not started"));
    }
    if (ended_at_unix_seconds < info_.started_at_unix_seconds) {
        return Result<bool>::Failure(
            MakeError(ErrorCode::kInvalidArgument, "Shutdown timestamp precedes session start"));
    }
    info_.state = RecoverySessionState::kCleanShutdown;
    info_.ended_at_unix_seconds = ended_at_unix_seconds;
    return Result<bool>::Success(true);
}

RecoverySessionInfo RecoverySessionManager::Snapshot() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return info_;
}

bool RecoverySessionManager::IsActive() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return initialized_ && (info_.state == RecoverySessionState::kActive ||
                            info_.state == RecoverySessionState::kRecoveredFromCrash);
}

}  // namespace adamz::core
