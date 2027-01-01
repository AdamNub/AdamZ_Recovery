#pragma once

#include <cstddef>
#include <cstdint>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include "adamz/core/types.h"

namespace adamz::backup {

constexpr std::size_t kMaxIndexedBackups = 128;

struct BackupManifestRecord {
    std::string backup_id;
    std::uint64_t created_at_unix_seconds{0};
    std::string hardware_id;
    std::string destination_reference;
    std::uint64_t total_bytes{0};
    std::string sha256;
    bool integrity_verified{false};
    std::vector<std::string> partitions;
    std::string note;
};

struct BackupMetadataFilter {
    std::optional<std::string> hardware_id;
    std::optional<bool> integrity_verified;
    std::size_t limit{50};
    bool newest_first{true};
};

core::Result<bool> ValidateBackupManifestRecord(const BackupManifestRecord& record);

// Metadata-only backup catalog and validator.
// Indexes manifests, checks shape/digest/uniqueness, and filters history.
// Contains NO backup writer or restore engine.
class BackupMetadataManager final {
public:
    explicit BackupMetadataManager(std::size_t max_records = kMaxIndexedBackups);

    core::Result<bool> Register(BackupManifestRecord record);
    core::Result<BackupManifestRecord> Get(const std::string& backup_id) const;
    core::Result<bool> Remove(const std::string& backup_id);
    core::Result<bool> MarkIntegrityVerified(const std::string& backup_id, bool verified);
    core::Result<std::vector<BackupManifestRecord>> Query(
        const BackupMetadataFilter& filter = {}) const;
    std::size_t Size() const;

private:
    std::size_t max_records_;
    mutable std::mutex mutex_;
    std::vector<BackupManifestRecord> records_;
};

}  // namespace adamz::backup
