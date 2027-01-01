#pragma once

#include <cstddef>
#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

#include "adamz/core/types.h"

namespace adamz::core {

constexpr std::size_t kMaxSessionOperations = 256;

enum class RecoverySessionState {
    kActive,
    kShuttingDown,
    kCleanShutdown,
    kRecoveredFromCrash,
};

struct SessionOperationRecord {
    std::uint64_t sequence{0};
    std::string operation_id;
    std::string operation_type;
    std::string outcome;
    std::uint64_t timestamp_unix_seconds{0};
};

struct RecoverySessionInfo {
    std::string session_id;
    RecoverySessionState state{RecoverySessionState::kActive};
    std::uint64_t started_at_unix_seconds{0};
    std::uint64_t ended_at_unix_seconds{0};
    bool previous_session_unclean{false};
    std::vector<SessionOperationRecord> operations;
};

const char* SessionStateToString(RecoverySessionState state) noexcept;

// Tracks the current recovery boot session ID, lifecycle transitions,
// clean shutdown/restart state, and bounded operation history.
class RecoverySessionManager final {
public:
    RecoverySessionManager() = default;

    Result<bool> BeginSession(const std::string& session_id,
                              std::uint64_t started_at_unix_seconds,
                              bool previous_session_unclean = false);

    Result<SessionOperationRecord> RecordOperation(const std::string& operation_id,
                                                   const std::string& operation_type,
                                                   const std::string& outcome,
                                                   std::uint64_t timestamp_unix_seconds);

    Result<bool> BeginShutdown();
    Result<bool> FinishCleanShutdown(std::uint64_t ended_at_unix_seconds);

    RecoverySessionInfo Snapshot() const;
    bool IsActive() const;

private:
    mutable std::mutex mutex_;
    bool initialized_{false};
    std::uint64_t next_seq_{1};
    RecoverySessionInfo info_;
};

}  // namespace adamz::core
