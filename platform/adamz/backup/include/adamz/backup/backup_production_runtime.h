#pragma once

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "adamz/backup/backup_runtime.h"
#include "adamz/backup/file_backup_runtime.h"
#include "adamz/backup/registered_backup_mount_lifecycle.h"
#include "adamz/storage/registered_storage_directory_provider.h"

namespace adamz::backup {

// Production object-graph composition shared by recovery ports. Device code
// supplies verified mount identity, partition reading, approval and clock
// adapters; cryptographic providers are injected (normally BoringSSL-backed).
// All injected dependencies must outlive this object. The source location must
// be the opaque location registered by the verified mount source for the
// recovery's selected file-browsing root.
class BackupProductionRuntime final {
public:
    BackupProductionRuntime(
        storage::StorageLocation file_source_location,
        IBackupVerifiedMountSource& verified_mount_source,
        IBackupArchiveTokenProvider& archive_tokens,
        IBackupDigestProvider& digests,
        IBackupPartitionSource& partitions,
        IBackupApprovalGate& partition_approvals,
        IFileBackupApprovalGate& file_approvals,
        const IBackupClock& clock,
        // Optional restore adapters must outlive this production runtime.
        IFileRestoreApprovalGate* file_restore_approvals = nullptr,
        const IFileRestoreEnablementPolicy* file_restore_enablement = nullptr);

    BackupProductionRuntime(const BackupProductionRuntime&) = delete;
    BackupProductionRuntime& operator=(const BackupProductionRuntime&) = delete;

    bool RegisterTwrpRuntimeInitializer();
    // False means a mounted destination remains pinned. Keep this object and
    // its injected dependencies alive and retry until Stop() returns true.
    bool Stop();
    bool ready() const { return runtime_.ready(); }

    BackupRuntime& runtime() { return runtime_; }
    FileBackupRuntime& file_backup() { return file_backup_; }
    core::Result<std::string> MakeDestinationReference(
        const storage::StorageLocation& location, std::uint64_t mount_generation) {
        return archive_locations_.MakeDestinationReference(location, mount_generation);
    }
    storage::RegisteredStorageDirectoryProvider& storage_directories() {
        return directories_;
    }

private:
    storage::RegisteredStorageDirectoryProvider directories_;
    storage::PosixStorageOpaqueTokenProvider source_tokens_;
    RegisteredBackupArchiveLocationProvider archive_locations_;
    RegisteredBackupMountLifecycle mount_lifecycle_;
    FileBackupRuntime file_backup_;
    BackupRuntime runtime_;
};

}  // namespace adamz::backup
