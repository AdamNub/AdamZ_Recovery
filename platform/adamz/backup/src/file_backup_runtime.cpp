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
    FileBackupLimits limits)
    : source_(std::move(source_location), source_directories, source_tokens),
      archive_(archive_locations, archive_tokens, digests),
      service_(source_, archive_, approvals, digests, limits) {}

core::Result<std::uint32_t> FileBackupRuntime::RecoverDestination(
    const std::string& destination_reference) {
    if (destination_reference.empty() || destination_reference.size() > 512) {
        return core::Result<std::uint32_t>::Failure(
            {core::ErrorCode::kInvalidArgument,
             "A bounded opaque destination reference is required.",
             "file-backup-runtime", false, false});
    }
    std::lock_guard<std::mutex> lock(mutex_);
    ready_destinations_.erase(destination_reference);
    auto recovered = archive_.RecoverStaleTransactions(destination_reference);
    if (!recovered.ok()) return recovered;
    ready_destinations_.insert(destination_reference);
    return recovered;
}

bool FileBackupRuntime::InvalidateDestination(
    const std::string& destination_reference) {
    std::lock_guard<std::mutex> lock(mutex_);
    return ready_destinations_.erase(destination_reference) == 1;
}

core::Result<std::uint32_t> FileBackupRuntime::OnDestinationMounted(
    const std::string& destination_reference) {
    return RecoverDestination(destination_reference);
}

core::Result<bool> FileBackupRuntime::OnDestinationUnmounting(
    const std::string& destination_reference) {
    InvalidateDestination(destination_reference);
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

bool FileBackupRuntime::IsDestinationReady(
    const std::string& destination_reference) const {
    std::lock_guard<std::mutex> lock(mutex_);
    return ready_destinations_.find(destination_reference) != ready_destinations_.end();
}

}  // namespace adamz::backup
