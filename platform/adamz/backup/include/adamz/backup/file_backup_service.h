#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "adamz/core/types.h"
#include "adamz/backup/streaming_backup_service.h"

namespace adamz::backup {

enum class FileBackupEntryType { kRegularFile, kDirectory };

struct FileBackupEntry {
    std::string opaque_entry_id;
    std::string name;
    FileBackupEntryType type{FileBackupEntryType::kRegularFile};
    std::uint64_t size_bytes{0};
    std::uint32_t mode{0};
    std::int64_t modified_time_ns{0};
    std::int64_t change_time_ns{0};
};

struct FileBackupRecord {
    std::string relative_path;
    FileBackupEntryType type{FileBackupEntryType::kRegularFile};
    std::uint64_t size_bytes{0};
    std::uint32_t mode{0};
    std::int64_t modified_time_ns{0};
    std::int64_t change_time_ns{0};
    std::string content_digest;
};

struct FileBackupManifest {
    std::uint32_t format_version{1};
    std::vector<FileBackupRecord> entries;
    std::uint64_t total_bytes{0};
};

class IFileBackupSource {
public:
    virtual ~IFileBackupSource() = default;
    // Adapters must return only regular files/directories, never follow symlinks,
    // and bind opaque IDs to the current mount/file identity.
    virtual core::Result<FileBackupEntry> Stat(const std::string& opaque_entry_id) = 0;
    virtual core::Result<std::vector<FileBackupEntry>> ListChildren(
        const std::string& directory_entry_id, const std::string& page_token,
        std::string* next_page_token) = 0;
    virtual core::Result<std::vector<std::uint8_t>> Read(
        const std::string& file_entry_id, std::uint64_t offset,
        std::uint32_t length) = 0;
};

class IFileBackupApprovalGate {
public:
    virtual ~IFileBackupApprovalGate() = default;
    // Must consume a one-time approval bound to this exact destination and
    // ordered selection; a nonempty string alone is not authorization.
    virtual core::Result<bool> ConsumeApproval(
        const std::string& authorization_reference,
        const std::string& destination_reference,
        const std::vector<std::string>& selected_entry_ids) = 0;
};

class IFileBackupArchive {
public:
    virtual ~IFileBackupArchive() = default;
    virtual core::Result<std::string> Begin(const std::string& destination_reference) = 0;
    virtual core::Result<bool> AddEntry(
        const std::string& transaction_reference, const FileBackupRecord& entry) = 0;
    virtual core::Result<bool> WriteChunk(
        const std::string& transaction_reference, const std::string& relative_path,
        std::uint64_t offset, const std::vector<std::uint8_t>& bytes) = 0;
    // Commit must publish data and manifest atomically, or publish neither.
    virtual core::Result<std::string> Commit(
        const std::string& transaction_reference, const FileBackupManifest& manifest) = 0;
    virtual core::Result<bool> Abort(const std::string& transaction_reference) = 0;
};

struct FileBackupLimits {
    std::uint32_t chunk_bytes{1024U * 1024U};
    std::size_t max_entries{100000};
    std::size_t max_depth{64};
    std::size_t max_path_bytes{4096};
    std::size_t max_page_entries{256};
    std::size_t max_pages_per_directory{4096};
    std::uint64_t max_total_bytes{4ULL * 1024ULL * 1024ULL * 1024ULL * 1024ULL};
};

class FileBackupService final {
public:
    FileBackupService(IFileBackupSource& source, IFileBackupArchive& archive,
                      IFileBackupApprovalGate& approvals, IBackupDigestProvider& digests,
                      FileBackupLimits limits = {});
    core::Result<std::string> Create(
        const std::string& destination_reference,
        const std::vector<std::string>& selected_entry_ids,
        const std::string& authorization_reference);

private:
    IFileBackupSource& source_;
    IFileBackupArchive& archive_;
    IFileBackupApprovalGate& approvals_;
    IBackupDigestProvider& digests_;
    FileBackupLimits limits_;
};

}  // namespace adamz::backup
