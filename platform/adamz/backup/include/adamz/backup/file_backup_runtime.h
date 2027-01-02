#pragma once

#include <memory>
#include <mutex>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "adamz/backup/file_backup_service.h"
#include "adamz/backup/backup_destination_lifecycle_participant.h"
#include "adamz/backup/posix_file_backup_archive.h"
#include "adamz/backup/posix_file_backup_source.h"
#include "adamz/backup/posix_file_restore_service.h"

namespace adamz::backup {

// Owns the universal recursive file-backup pipeline. Device ports inject only
// trusted storage/archive providers and a one-time approval implementation.
// A destination must complete stale-transaction recovery after every mount
// before Create() is admitted; InvalidateDestination() is called before unmount.
class FileBackupRuntime final : public IBackupDestinationLifecycleParticipant {
public:
    FileBackupRuntime(storage::StorageLocation source_location,
                      storage::IStorageDirectoryProvider& source_directories,
                      storage::IStorageOpaqueTokenProvider& source_tokens,
                      IBackupArchiveLocationProvider& archive_locations,
                      IBackupArchiveTokenProvider& archive_tokens,
                      IBackupDigestProvider& digests,
                      IFileBackupApprovalGate& approvals,
                      FileBackupLimits limits = {},
                      // All injected restore adapters must outlive this runtime. If no staging
                      // provider is supplied, the runtime owns the generic POSIX provider.
                      IFileRestoreApprovalGate* restore_approvals = nullptr,
                      const IFileRestoreEnablementPolicy* restore_enablement = nullptr,
                      IFileRestoreStagingProvider* restore_staging = nullptr);

    FileBackupRuntime(const FileBackupRuntime&) = delete;
    FileBackupRuntime& operator=(const FileBackupRuntime&) = delete;

    core::Result<std::uint32_t> RecoverDestination(
        const std::string& destination_reference);
    core::Result<std::uint32_t> OnDestinationMounted(
        const std::string& destination_reference) override;
    core::Result<bool> OnDestinationUnmounting(
        const std::string& destination_reference) override;
    bool InvalidateDestination(const std::string& destination_reference);
    // Browse the currently mounted source through opaque, generation-bound IDs.
    core::Result<std::vector<FileBackupEntry>> ListRoot(
        const std::string& page_token, std::string* next_page_token);
    core::Result<FileBackupEntry> Stat(const std::string& opaque_entry_id);
    core::Result<std::vector<FileBackupEntry>> ListChildren(
        const std::string& directory_entry_id, const std::string& page_token,
        std::string* next_page_token);
    core::Result<std::string> Create(
        const std::string& destination_reference,
        const std::vector<std::string>& selected_entry_ids,
        const std::string& authorization_reference);
    // Reconcile pending file-restore transactions for a mounted target before
    // advertising restore capability for that target.
    core::Result<bool> RecoverRestoreTarget(
        const std::string& backup_reference,
        const storage::StorageLocation& target_location,
        const std::string& target_reference,
        std::uint64_t expected_mount_generation);
    bool InvalidateRestoreTarget(const std::string& target_reference,
                                 std::uint64_t mount_generation);
    bool IsRestoreTargetReady(const std::string& target_reference,
                              std::uint64_t mount_generation) const;
    // Restores selected archive paths into a new directory on a verified,
    // generation-bound storage location. Unavailable without an approval gate.
    core::Result<std::string> Restore(
        const std::string& backup_destination_reference,
        const std::string& backup_reference,
        const storage::StorageLocation& target_location,
        const std::string& target_reference,
        std::uint64_t expected_mount_generation,
        const std::string& new_directory_name,
        const std::vector<std::string>& selected_paths,
        const std::string& authorization_reference);
    bool IsDestinationReady(const std::string& destination_reference) const;

private:
    PosixFileBackupSource source_;
    PosixFileBackupArchive archive_;
    FileBackupService service_;
    PosixFileRestoreStagingProvider default_restore_staging_;
    std::unique_ptr<PosixFileRestoreService> restore_service_;
    mutable std::mutex mutex_;
    std::set<std::string> ready_destinations_;
    std::map<std::string, std::uint64_t> ready_restore_targets_;
};

}  // namespace adamz::backup
