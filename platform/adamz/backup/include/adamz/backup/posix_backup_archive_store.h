#pragma once

#include <map>
#include <mutex>
#include <string>

#include "adamz/backup/backup_archive_startup_recovery.h"

namespace adamz::backup {

// Trusted adapters translate opaque user-facing storage references into
// already-open directory file descriptors. The returned descriptor is owned
// by the caller and must refer to a directory opened without symlink traversal.
class IBackupArchiveLocationProvider {
public:
    virtual ~IBackupArchiveLocationProvider() = default;
    virtual core::Result<int> OpenDestinationDirectory(
        const std::string& destination_reference) = 0;
    virtual core::Result<int> OpenBackupDirectory(
        const std::string& backup_reference) = 0;
    virtual core::Result<std::string> MakeBackupReference(
        const std::string& destination_reference,
        const std::string& archive_directory_name) = 0;
};

class IBackupArchiveTokenProvider {
public:
    virtual ~IBackupArchiveTokenProvider() = default;
    // Must return an unpredictable, filesystem-safe token from a CSPRNG.
    virtual core::Result<std::string> GenerateToken() = 0;
};

// POSIX directory-backed archive. It uses openat/O_NOFOLLOW, regular-file
// checks, bounded binary manifests, fsync and same-directory rename. It never
// accepts or returns a raw filesystem path.
class PosixBackupArchiveStore final : public IBackupArchiveStore,
                                    public IBackupArchiveStartupRecovery {
public:
    PosixBackupArchiveStore(IBackupArchiveLocationProvider& locations,
                            IBackupArchiveTokenProvider& tokens)
        : locations_(locations), tokens_(tokens) {}

    core::Result<std::string> Begin(
        const std::string& destination_reference,
        const std::string& hardware_id,
        std::uint64_t catalog_generation) override;
    core::Result<bool> WriteChunk(
        const std::string& transaction_reference,
        const std::string& logical_partition,
        std::uint64_t offset,
        const std::vector<std::uint8_t>& bytes) override;
    core::Result<std::string> Commit(
        const std::string& transaction_reference,
        const BackupManifest& manifest) override;
    core::Result<bool> Abort(const std::string& transaction_reference) override;
    core::Result<BackupManifest> LoadManifest(
        const std::string& backup_reference) override;
    core::Result<std::vector<std::uint8_t>> ReadChunk(
        const std::string& backup_reference,
        const std::string& logical_partition,
        std::uint64_t offset,
        std::uint32_t length) override;

    // Removes only orphaned .adamz-tmp-* directories for this trusted
    // destination. Active transactions owned by this instance are skipped.
    core::Result<std::uint32_t> RecoverStaleTransactions(
        const std::string& destination_reference) override;

private:
    struct Transaction {
        std::string destination_reference;
        std::string staging_directory;
        std::string hardware_id;
        std::uint64_t catalog_generation{0};
    };

    IBackupArchiveLocationProvider& locations_;
    IBackupArchiveTokenProvider& tokens_;
    std::mutex mutex_;
    std::map<std::string, Transaction> transactions_;
};

}  // namespace adamz::backup
