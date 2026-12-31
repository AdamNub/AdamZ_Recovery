#pragma once

#include <cstdint>
#include <string>

#include "adamz/backup/posix_backup_archive_store.h"
#include "adamz/storage/posix_read_only_storage_provider.h"

namespace adamz::backup {

// Resolves opaque archive references through the trusted storage directory
// broker. No filesystem path is accepted or returned by this adapter.
//
// Destination references are produced by the recovery mount adapter using
// MakeDestinationReference(). Backup references are scoped to that same
// registered storage location and one validated archive directory name.
class RegisteredBackupArchiveLocationProvider final
    : public IBackupArchiveLocationProvider {
public:
    explicit RegisteredBackupArchiveLocationProvider(
        storage::IStorageDirectoryProvider& directories)
        : directories_(directories) {}

    core::Result<std::string> MakeDestinationReference(
        const storage::StorageLocation& location,
        std::uint64_t mount_generation) const;

    // Integer-only methods are compatibility shims. Production archive
    // implementations use the leased handle methods below.
    core::Result<int> OpenDestinationDirectory(
        const std::string& destination_reference) override;
    core::Result<int> OpenBackupDirectory(
        const std::string& backup_reference) override;
    core::Result<BackupArchiveDirectoryHandle> OpenDestinationDirectoryHandle(
        const std::string& destination_reference) override;
    core::Result<BackupArchiveDirectoryHandle> OpenBackupDirectoryHandle(
        const std::string& backup_reference) override;
    core::Result<std::string> MakeBackupReference(
        const std::string& destination_reference,
        const std::string& archive_directory_name) override;
    core::Result<std::string> DestinationReferenceForBackup(
        const std::string& backup_reference) override;

private:
    struct ParsedReference {
        storage::StorageLocation location;
        std::string archive_directory_name;
        bool backup{false};
        std::uint64_t mount_generation{0};
    };

    static bool ValidLocation(const storage::StorageLocation& location);
    static bool ValidArchiveDirectoryName(const std::string& name);
    static std::string EncodeHex(const std::string& value);
    static bool DecodeHex(const std::string& value, std::string* decoded);
    static core::Result<ParsedReference> ParseReference(
        const std::string& reference, bool require_backup);

    storage::IStorageDirectoryProvider& directories_;
};

}  // namespace adamz::backup
