#pragma once

#include <optional>
#include <string>

#include "adamz/core/recovery_session_manager.h"

namespace adamz::core {

struct PersistedSessionMarker {
    std::string session_id;
    RecoverySessionState state{RecoverySessionState::kActive};
    std::uint64_t started_at_unix_seconds{0};
    std::uint64_t ended_at_unix_seconds{0};
};

// Returns true when a previous session marker exists and did NOT finish cleanly.
bool WasPreviousSessionUnclean(const std::optional<PersistedSessionMarker>& marker) noexcept;

// Crash-safe, owner-only POSIX marker store for RecoverySessionManager
// (mode 0600, O_NOFOLLOW, FNV-1a checksum, fsync + atomic rename).
class PosixSessionStateStore final {
public:
    explicit PosixSessionStateStore(std::string path);

    Result<std::optional<PersistedSessionMarker>> Load() const;
    Result<bool> Save(const PersistedSessionMarker& marker) const;
    const std::string& Path() const noexcept { return path_; }

private:
    std::string path_;
};

}  // namespace adamz::core
