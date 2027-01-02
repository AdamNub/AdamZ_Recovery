#pragma once

#include <string>
#include <vector>

#include "adamz/backup/backup_scheduler.h"

namespace adamz::backup {

constexpr std::size_t kMaxBackupSchedules = 16;

// Crash-safe, owner-only POSIX file backend for BackupSchedulePolicy records.
// Uses O_NOFOLLOW, single-link regular-file verification, mode-0600 permissions,
// FNV-1a integrity verification, fsync, and atomic rename.
class PosixBackupScheduleStore final {
public:
    explicit PosixBackupScheduleStore(std::string path);

    core::Result<std::vector<BackupSchedulePolicy>> Load() const;
    core::Result<bool> Save(const std::vector<BackupSchedulePolicy>& policies) const;
    const std::string& Path() const noexcept { return path_; }

private:
    std::string path_;
};

}  // namespace adamz::backup
