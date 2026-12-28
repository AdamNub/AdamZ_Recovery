#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "adamz/core/types.h"

namespace adamz::backup {

struct BackupItem {
    std::string logical_partition;
    std::uint64_t size_bytes{0};
    std::string content_digest;
};

struct BackupManifest {
    std::uint32_t format_version{1};
    std::string device_identity;
    std::string created_at_utc;
    std::vector<BackupItem> items;
    bool encrypted{false};
    std::string crypto_profile;
};

struct BackupPlan {
    std::string destination_reference;
    std::vector<std::string> logical_partitions;
    bool encrypt{false};
};

class IBackupService {
public:
    virtual ~IBackupService() = default;
    virtual core::Result<std::string> Create(
        const BackupPlan& plan, const std::string& authorization_reference) = 0;
    virtual core::Result<BackupManifest> Inspect(
        const std::string& backup_reference) = 0;
    virtual core::Result<bool> Verify(
        const std::string& backup_reference) = 0;
    virtual core::Result<std::string> Restore(
        const std::string& backup_reference,
        const std::vector<std::string>& selected_partitions,
        const std::string& authorization_reference) = 0;
};

// Cryptographic suite, KDF parameters, key wrapping and recovery-key design
// must be reviewed separately before an encrypted format is implemented.
}  // namespace adamz::backup
