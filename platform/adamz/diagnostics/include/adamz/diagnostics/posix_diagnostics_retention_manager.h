#pragma once

#include <cstdint>

namespace adamz::diagnostics {

// Aggregate recovery-archive retention. The caller must hold the shared
// boot-diagnostics.lock in the verified private archive directory.
class PosixDiagnosticsRetentionManager final {
public:
    static constexpr std::uint64_t kMaxArchiveBytes = 2ULL * 1024ULL * 1024ULL;
    static bool EnforceLocked(int archive_directory_fd,
                              std::uint64_t max_bytes = kMaxArchiveBytes);
};

}  // namespace adamz::diagnostics
