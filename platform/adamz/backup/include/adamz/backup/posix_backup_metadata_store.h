#pragma once

#include <string>
#include <vector>

#include "adamz/backup/backup_metadata_manager.h"

namespace adamz::backup {

// Crash-safe, owner-only POSIX store for BackupManifestRecord indexes
// (mode 0600, O_NOFOLLOW, single-link check, FNV-1a checksum, atomic rename).
class PosixBackupMetadataStore final {
public:
    explicit PosixBackupMetadataStore(std::string path);

    core::Result<std::vector<BackupManifestRecord>> Load() const;
    core::Result<bool> Save(const std::vector<BackupManifestRecord>& records) const;
    const std::string& Path() const noexcept { return path_; }

private:
    std::string path_;
};

}  // namespace adamz::backup
