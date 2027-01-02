#include "adamz/backup/file_backup_runtime.h"

#include <utility>

namespace adamz::backup {
namespace {
core::Error NotReady() {
    return {core::ErrorCode::kPreconditionFailed,
            "File-backup destination has not completed recovery for its current mount.",
            "file-backup-runtime", false, false};
}
}  // namespace

FileBackupRuntime::FileBackupRuntime(
    storage::StorageLocation source_location,
    storage::IStorageDirectoryProvider& source_directories,
    storage::IStorageOpaqueTokenProvider& source_tokens,
    IBackupArchiveLocationProvider& archive_locations,
    IBackupArchiveTokenProvider& archive_tokens,
    IBackupDigestProvider& digests,
    IFileBackupApprovalGate& approvals,
    FileBackupLimits limits,
    IFileRestoreApprovalGate* restore_approvals,
    const IFileRestoreEnablementPolicy* restore_enablement,
    IFileRestoreStagingProvider* restore_staging)
    : source_(std::move(source_location), source_directories, source_tokens),
      archive_(archive_locations, archive_tokens, digests),
      service_(source_, archive_, approvals, digests, limits) {
    if (restore_approvals != nullptr && restore_enablement != nullptr) {
        IFileRestoreStagingProvider& staging_provider = restore_staging != nullptr
            ? *restore_staging : static_cast<IFileRestoreStagingProvider&>(default_restore_staging_);
        restore_service_.reset(new PosixFileRestoreService(
            source_directories, staging_provider, source_tokens, archive_, digests,
            *restore_approvals, *restore_enablement));
    }
}

core::Result<std::uint32_t> FileBackupRuntime::RecoverDestination(
    const std::string& destination_reference) {
    if (destination_reference.empty() || destination_reference.size() > 1024) {
        return core::Result<std::uint32_t>::Failure(
            {core::ErrorCode::kInvalidArgument,
             "A bounded opaque destination reference is required.",
             "file-backup-runtime", false, false});
    }
    std::lock_guard<std::mutex> lock(mutex_);
    ready_destinations_.erase(destination_reference);
    ready_restore_targets_.erase(destination_reference);
    auto recovered = archive_.RecoverStaleTransactions(destination_reference);
    if (!recovered.ok()) return recovered;
    ready_destinations_.insert(destination_reference);
    return recovered;
}

bool FileBackupRuntime::InvalidateDestination(
    const std::string& destination_reference) {
    std::lock_guard<std::mutex> lock(mutex_);
    const bool removed = ready_destinations_.erase(destination_reference) == 1;
    (void)ready_restore_targets_.erase(destination_reference);
    return removed;
}

core::Result<std::uint32_t> FileBackupRuntime::OnDestinationMounted(
    const std::string& destination_reference) {
    return RecoverDestination(destination_reference);
}

core::Result<bool> FileBackupRuntime::OnDestinationUnmounting(
    const std::string& destination_reference) {
    InvalidateDestination(destination_reference);
    (void)InvalidateRestoreTarget(destination_reference, 0);
    return core::Result<bool>::Success(true);
}

core::Result<std::vector<FileBackupEntry>> FileBackupRuntime::ListRoot(
    const std::string& page_token, std::string* next_page_token) {
    return source_.ListRoot(page_token, next_page_token);
}

core::Result<FileBackupEntry> FileBackupRuntime::Stat(
    const std::string& opaque_entry_id) {
    return source_.Stat(opaque_entry_id);
}

core::Result<std::vector<FileBackupEntry>> FileBackupRuntime::ListChildren(
    const std::string& directory_entry_id, const std::string& page_token,
    std::string* next_page_token) {
    return source_.ListChildren(directory_entry_id, page_token, next_page_token);
}

core::Result<std::string> FileBackupRuntime::Create(
    const std::string& destination_reference,
    const std::vector<std::string>& selected_entry_ids,
    const std::string& authorization_reference) {
    // Serialize creation with unmount invalidation. The source adapter also
    // checks its mount generation on every operation and fails closed on loss.
    std::lock_guard<std::mutex> lock(mutex_);
    if (ready_destinations_.find(destination_reference) == ready_destinations_.end()) {
        return core::Result<std::string>::Failure(NotReady());
    }
    return service_.Create(destination_reference, selected_entry_ids,
                           authorization_reference);
}

core::Result<bool> FileBackupRuntime::RecoverRestoreTarget(
    const std::string& backup_reference,
    const storage::StorageLocation& target_location,
    const std::string& target_reference,
    std::uint64_t expected_mount_generation) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (restore_service_ == nullptr) {
        return core::Result<bool>::Failure(
            {core::ErrorCode::kUnsupportedCapability,
             "File-restore recovery is unavailable until trusted adapters are registered.",
             "file-backup-runtime", false, false});
    }
    ready_restore_targets_.erase(target_reference);
    auto recovered = restore_service_->RecoverPendingTransactions(
        backup_reference, target_location, target_reference,
        expected_mount_generation);
    if (!recovered.ok()) return recovered;
    if (ready_restore_targets_.find(target_reference) == ready_restore_targets_.end() &&
        ready_restore_targets_.size() >= 128) {
        return core::Result<bool>::Failure(
            {core::ErrorCode::kResourceBusy,
             "Too many mounted restore targets are registered; invalidate an unmounted target first.",
             "file-backup-runtime", true, false});
    }
    try {
        ready_restore_targets_[target_reference] = expected_mount_generation;
    } catch (...) {
        return core::Result<bool>::Failure(
            {core::ErrorCode::kInternalError,
             "Unable to record the reconciled restore target mount.",
             "file-backup-runtime", false, false});
    }
    return recovered;
}

bool FileBackupRuntime::InvalidateRestoreTarget(
    const std::string& target_reference, std::uint64_t mount_generation) {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto found = ready_restore_targets_.find(target_reference);
    if (found == ready_restore_targets_.end() ||
        (mount_generation != 0 && found->second != mount_generation)) return false;
    ready_restore_targets_.erase(found);
    return true;
}

bool FileBackupRuntime::IsRestoreTargetReady(
    const std::string& target_reference, std::uint64_t mount_generation) const {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto found = ready_restore_targets_.find(target_reference);
    return found != ready_restore_targets_.end() && found->second == mount_generation;
}

core::Result<std::string> FileBackupRuntime::Restore(
    const std::string& backup_destination_reference,
    const std::string& backup_reference,
    const storage::StorageLocation& target_location,
    const std::string& target_reference,
    std::uint64_t expected_mount_generation,
    const std::string& new_directory_name,
    const std::vector<std::string>& selected_paths,
    const std::string& authorization_reference) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (restore_service_ == nullptr) {
        return core::Result<std::string>::Failure(
            {core::ErrorCode::kUnsupportedCapability,
             "File/folder restore is disabled until trusted approval and validated capability policy are registered.",
             "file-backup-runtime", false, false});
    }
    const auto target_ready = ready_restore_targets_.find(target_reference);
    if (target_ready == ready_restore_targets_.end() ||
        target_ready->second != expected_mount_generation) {
        return core::Result<std::string>::Failure(
            {core::ErrorCode::kPreconditionFailed,
             "Restore target has not completed startup transaction recovery for this mount generation.",
             "file-backup-runtime", false, false});
    }
    auto resolved_destination =
        archive_.DestinationReferenceForBackup(backup_reference);
    if (!resolved_destination.ok())
        return core::Result<std::string>::Failure(resolved_destination.error());
    if (resolved_destination.value() != backup_destination_reference) {
        return core::Result<std::string>::Failure(
            {core::ErrorCode::kPreconditionFailed,
             "Restore backup reference does not belong to the supplied ready destination.",
             "file-backup-runtime", false, false});
    }
    if (ready_destinations_.find(backup_destination_reference) ==
        ready_destinations_.end()) {
        return core::Result<std::string>::Failure(NotReady());
    }
    return restore_service_->Restore(
        backup_reference, target_location, target_reference,
        expected_mount_generation, new_directory_name, selected_paths,
        authorization_reference);
}

bool FileBackupRuntime::IsDestinationReady(
    const std::string& destination_reference) const {
    std::lock_guard<std::mutex> lock(mutex_);
    return ready_destinations_.find(destination_reference) != ready_destinations_.end();
}

}  // namespace adamz::backup
