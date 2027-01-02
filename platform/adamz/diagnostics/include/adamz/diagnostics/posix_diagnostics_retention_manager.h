#pragma once

#include <cstdint>
#include <string>
#include <sys/types.h>
#include <unistd.h>

namespace adamz::diagnostics {

// Aggregate recovery-archive retention. The caller must hold the shared
// boot-diagnostics.lock in the verified private archive directory.
class PosixDiagnosticsRetentionManager final {
public:
    static constexpr std::uint64_t kMaxArchiveBytes = 2ULL * 1024ULL * 1024ULL;
    static constexpr std::uint64_t kMaxRomSpoolBytes = 2ULL * 1024ULL * 1024ULL;
    static bool MakeRoomLocked(int archive_directory_fd,
                               std::uint64_t incoming_bytes,
                               std::uint64_t max_bytes = kMaxArchiveBytes,
                               uid_t expected_owner_uid = geteuid());
    static bool EnforceLocked(int archive_directory_fd,
                              std::uint64_t max_bytes = kMaxArchiveBytes,
                              uid_t expected_owner_uid = geteuid()) {
        return MakeRoomLocked(archive_directory_fd, 0, max_bytes, expected_owner_uid);
    }

    // The caller must hold the ROM spool lock first, then the recovery archive
    // lock. This fixed order matches the importer (spool -> archive). The
    // expected owner UIDs allow either side to coordinate when both pools are
    // mounted, even though the ROM service and recovery process have distinct
    // UIDs. A pool that is not mounted falls back to its local 2 MiB ceiling;
    // both physical ceilings guarantee the 4 MiB combined bound at all times.
    static constexpr std::uint64_t kMaxCombinedBytes = 4ULL * 1024ULL * 1024ULL;
    static bool MakeRoomGlobalLocked(int archive_directory_fd,
                                     int rom_spool_directory_fd,
                                     uid_t expected_spool_owner_uid,
                                     std::uint64_t incoming_bytes,
                                     const std::string& protected_spool_record_id,
                                     std::uint64_t max_bytes = kMaxCombinedBytes,
                                     uid_t expected_archive_owner_uid = geteuid());
    static bool EnforceGlobalLocked(int archive_directory_fd,
                                    int rom_spool_directory_fd, uid_t expected_spool_owner_uid,
                                    std::uint64_t max_bytes = kMaxCombinedBytes,
                                    uid_t expected_archive_owner_uid = geteuid());
    static bool EnforceGlobal(const std::string& archive_directory,
                              const std::string& rom_spool_directory,
                              uid_t expected_spool_owner_uid,
                              uid_t expected_archive_owner_uid = geteuid());
};

}  // namespace adamz::diagnostics
