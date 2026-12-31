#pragma once

#include <cstddef>
#include <map>
#include <mutex>
#include <set>
#include <string>

#include "adamz/backup/file_backup_service.h"
#include "adamz/backup/posix_backup_archive_store.h"

namespace adamz::backup {

// Separate directory-backed format for arbitrary relative file/folder paths.
// It does not reuse the partition archive's restricted partition-name format.
class IFileBackupArchiveReader {
public:
    virtual ~IFileBackupArchiveReader() = default;
    virtual core::Result<FileBackupManifest> LoadManifest(const std::string& backup_reference) = 0;
    virtual core::Result<std::vector<std::uint8_t>> ReadChunk(
        const std::string& backup_reference, const std::string& relative_path,
        std::uint64_t offset, std::uint32_t length) = 0;
    virtual core::Result<bool> Verify(const std::string& backup_reference) = 0;
    virtual core::Result<std::string> DestinationReferenceForBackup(
        const std::string&) {
        return core::Result<std::string>::Failure(
            {core::ErrorCode::kUnsupportedCapability,
             "File archive cannot resolve its destination identity.",
             "file-backup-archive", false, false});
    }
};

class PosixFileBackupArchive final : public IFileBackupArchive, public IFileBackupArchiveReader {
public:
    PosixFileBackupArchive(IBackupArchiveLocationProvider& locations,
        IBackupArchiveTokenProvider& tokens, IBackupDigestProvider& digests)
        : locations_(locations), tokens_(tokens), digests_(digests) {}

    core::Result<std::string> Begin(const std::string& destination_reference) override;
    core::Result<bool> AddEntry(const std::string& transaction_reference,
                                const FileBackupRecord& entry) override;
    core::Result<bool> WriteChunk(const std::string& transaction_reference,
        const std::string& relative_path, std::uint64_t offset,
        const std::vector<std::uint8_t>& bytes) override;
    core::Result<std::string> Commit(const std::string& transaction_reference,
                                     const FileBackupManifest& manifest) override;
    core::Result<bool> Abort(const std::string& transaction_reference) override;
    static bool ValidRelativePath(const std::string& path);
    core::Result<FileBackupManifest> LoadManifest(const std::string& backup_reference) override;
    core::Result<std::vector<std::uint8_t>> ReadChunk(
        const std::string& backup_reference, const std::string& relative_path,
        std::uint64_t offset, std::uint32_t length) override;
    core::Result<bool> Verify(const std::string& backup_reference) override;
    core::Result<std::string> DestinationReferenceForBackup(
        const std::string& backup_reference) override;
    core::Result<std::uint32_t> RecoverStaleTransactions(const std::string& destination_reference);

private:
    struct Transaction {
        std::string destination_reference;
        std::string staging_name;
        std::string final_name;
        std::map<std::string, FileBackupRecord> entries;
        std::map<std::string, std::uint64_t> written_sizes;
        bool failed{false};
    };
    static core::Result<int> OpenParent(int root_fd, const std::string& path,
                                        std::string* leaf, bool create);
    static bool RemoveTree(int directory_fd, std::size_t depth = 0);
    core::Result<bool> VerifyStagedFile(int root_fd, const FileBackupRecord& entry);

    IBackupArchiveLocationProvider& locations_;
    IBackupArchiveTokenProvider& tokens_;
    IBackupDigestProvider& digests_;
    std::mutex mutex_;
    std::map<std::string, Transaction> transactions_;
};

}  // namespace adamz::backup
