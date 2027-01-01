#pragma once

#include <cstdint>

namespace adamz::diagnostics {

// Aggregate recovery-archive retention. The caller must hold the shared
// boot-diagnostics.lock in the verified private archive directory.
class PosixDiagnosticsRetentionManager final {
public:
    static constexpr std::uint64_t kMaxArchiveBytes = 2ULL * 1024ULL * 1024ULL;
    static bool MakeRoomLocked(int archive_directory_fd,
                               std::uint64_t incoming_bytes,
                               std::uint64_t max_bytes = kMaxArchiveBytes);
    static bool EnforceLocked(int archive_directory_fd,
                              std::uint64_t max_bytes = kMaxArchiveBytes) {
        return MakeRoomLocked(archive_directory_fd, 0, max_bytes);
    }
};

}  // namespace adamz::diagnostics
