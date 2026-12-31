#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <mutex>
#include <string>

#include "adamz/backup/file_backup_service.h"
#include "adamz/storage/posix_read_only_storage_provider.h"

namespace adamz::backup {

struct PosixFileBackupSourceLimits {
    std::size_t page_entries{128};
    std::size_t max_directory_entries{4096};
    std::size_t max_cached_references{8192};
    std::uint32_t max_read_bytes{1024U * 1024U};
};

// Recursive, read-only source adapter. It binds opaque IDs to a mount
// generation and inode identity, traverses with openat/O_NOFOLLOW, and never
// accepts caller-supplied filesystem paths.
class PosixFileBackupSource final : public IFileBackupSource {
public:
    PosixFileBackupSource(storage::StorageLocation location,
        storage::IStorageDirectoryProvider& directories,
        storage::IStorageOpaqueTokenProvider& tokens,
        PosixFileBackupSourceLimits limits = {});

    core::Result<std::vector<FileBackupEntry>> ListRoot(
        const std::string& page_token, std::string* next_page_token);
    core::Result<FileBackupEntry> Stat(const std::string& opaque_entry_id) override;
    core::Result<std::vector<FileBackupEntry>> ListChildren(
        const std::string& directory_entry_id, const std::string& page_token,
        std::string* next_page_token) override;
    core::Result<std::vector<std::uint8_t>> Read(
        const std::string& file_entry_id, std::uint64_t offset,
        std::uint32_t length) override;

    // Purges opaque entry and pagination references for an invalidated mount
    // incarnation. The caller must first stop new source operations and drain
    // in-flight operations, then invalidate before releasing the mount.
    void InvalidateMountGeneration(std::uint64_t generation);
    void InvalidateAllReferences();

private:
    struct EntryReference {
        std::string relative_path;
        std::uint64_t generation{0};
        std::uint64_t device{0};
        std::uint64_t inode{0};
        FileBackupEntryType type{FileBackupEntryType::kRegularFile};
    };
    struct PageReference {
        std::string directory_id;
        std::string after_name;
        std::uint64_t generation{0};
    };

    core::Result<storage::StorageDirectoryHandle> OpenRoot() const;
    core::Result<int> OpenRelative(const storage::StorageDirectoryHandle& root,
                                   const std::string& relative_path,
                                   bool directory) const;
    core::Result<std::vector<FileBackupEntry>> ListDirectory(
        const std::string& directory_id, const std::string& relative_path,
        std::uint64_t generation, int directory_fd,
        const std::string& page_token, std::string* next_page_token);
    core::Result<std::string> NewToken() const;
    static bool ValidComponent(const std::string& component);
    static bool ValidToken(const std::string& token);

    storage::StorageLocation location_;
    storage::IStorageDirectoryProvider& directories_;
    storage::IStorageOpaqueTokenProvider& tokens_;
    PosixFileBackupSourceLimits limits_;
    mutable std::mutex mutex_;
    std::map<std::string, EntryReference> entries_;
    std::map<std::string, PageReference> pages_;
};

}  // namespace adamz::backup
