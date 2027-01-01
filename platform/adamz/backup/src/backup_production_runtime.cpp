#include "adamz/backup/backup_production_runtime.h"

#include <utility>

namespace adamz::backup {

BackupProductionRuntime::BackupProductionRuntime(
    storage::StorageLocation file_source_location,
    IBackupVerifiedMountSource& verified_mount_source,
    IBackupArchiveTokenProvider& archive_tokens,
    IBackupDigestProvider& digests,
    IBackupPartitionSource& partitions,
    IBackupApprovalGate& partition_approvals,
    IFileBackupApprovalGate& file_approvals,
    const IBackupClock& clock,
    IFileRestoreApprovalGate* file_restore_approvals,
    const IFileRestoreEnablementPolicy* file_restore_enablement,
    const storage::IStorageMountIdentityVerifier* mount_identity_verifier)
    : directories_(mount_identity_verifier),
      archive_locations_(directories_),
      mount_lifecycle_(verified_mount_source, directories_, archive_locations_),
      file_backup_(std::move(file_source_location), directories_, source_tokens_,
                   archive_locations_, archive_tokens, digests, file_approvals,
                   FileBackupLimits{}, file_restore_approvals,
                   file_restore_enablement),
      runtime_(archive_locations_, archive_tokens, partitions, digests,
               partition_approvals, clock,
               std::vector<ConfiguredBackupMountDestinationResolver::Binding>{},
               &file_backup_, &mount_lifecycle_) {}

bool BackupProductionRuntime::RegisterTwrpRuntimeInitializer() {
    return runtime_.RegisterTwrpRuntimeInitializer();
}

bool BackupProductionRuntime::Stop() {
    return runtime_.Stop();
}

}  // namespace adamz::backup
