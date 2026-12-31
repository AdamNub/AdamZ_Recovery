#pragma once

#include <mutex>
#include <vector>

#include "adamz/backup/backup_mount_lifecycle_startup_coordinator.h"
#include "adamz/backup/posix_backup_archive_store.h"
#include "adamz/backup/streaming_backup_service.h"

namespace adamz::backup {

// Owns the universal backup object graph. Device-specific code supplies
// trusted location, partition, approval and clock adapters. Mount destinations
// may use either the static exact-match resolver or verified registration.
// All injected adapters must outlive this runtime.
class BackupRuntime final {
public:
    BackupRuntime(IBackupArchiveLocationProvider& locations,
                  IBackupArchiveTokenProvider& tokens,
                  IBackupPartitionSource& partitions,
                  IBackupDigestProvider& digests,
                  IBackupApprovalGate& approvals,
                  const IBackupClock& clock,
                  const std::vector<ConfiguredBackupMountDestinationResolver::Binding>&
                      destination_bindings,
                  IBackupDestinationLifecycleParticipant* file_backup = nullptr,
                  IBackupMountRegistrationLifecycle* mount_registration = nullptr);
    ~BackupRuntime();

    BackupRuntime(const BackupRuntime&) = delete;
    BackupRuntime& operator=(const BackupRuntime&) = delete;

    // Call before TWRP Setup_Fstab_Partitions. The TWRP startup patch then
    // reconciles the actual mounted-partition snapshot before GUI readiness.
    bool RegisterTwrpRuntimeInitializer();
    bool UnregisterTwrpRuntimeInitializer();
    bool Initialize();
    // False means mount/descriptor cleanup is incomplete; keep this object and
    // all injected dependencies alive, then retry Stop().
    bool Stop();
    bool initialized() const;
    bool ready() const;

    StreamingBackupService& service() { return service_; }
    const ConfiguredBackupMountDestinationResolver& destination_resolver() const {
        return resolver_;
    }

private:
    PosixBackupArchiveStore archive_;
    BackupArchiveStartupRecovery recovery_;
    StartupGatedBackupArchiveStore gated_archive_;
    ConfiguredBackupMountDestinationResolver resolver_;
    BackupMountLifecycleStartupCoordinator coordinator_;
    StreamingBackupService service_;
    mutable std::mutex runtime_mutex_;
    bool initialized_{false};
    bool runtime_initializer_registered_{false};
    bool stopping_{false};
    IBackupMountRegistrationLifecycle* mount_registration_{nullptr};
    static int InitializeThunk(void* context);
};

}  // namespace adamz::backup
