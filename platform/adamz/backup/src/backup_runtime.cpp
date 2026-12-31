#include "adamz/backup/backup_runtime.h"

#include "adamz/backup/backup_mount_lifecycle.h"

namespace adamz::backup {

BackupRuntime::BackupRuntime(
    IBackupArchiveLocationProvider& locations,
    IBackupArchiveTokenProvider& tokens,
    IBackupPartitionSource& partitions,
    IBackupDigestProvider& digests,
    IBackupApprovalGate& approvals,
    const IBackupClock& clock,
    const std::vector<ConfiguredBackupMountDestinationResolver::Binding>&
        destination_bindings,
    IBackupDestinationLifecycleParticipant* file_backup,
    IBackupMountRegistrationLifecycle* mount_registration)
    : archive_(locations, tokens),
      recovery_(archive_),
      gated_archive_(archive_, recovery_),
      resolver_(destination_bindings),
      coordinator_(gated_archive_, resolver_, file_backup, mount_registration),
      service_(partitions, gated_archive_, digests, approvals, clock),
      mount_registration_(mount_registration) {}

BackupRuntime::~BackupRuntime() {
    Stop();
}

bool BackupRuntime::RegisterTwrpRuntimeInitializer() {
    if (runtime_initializer_registered_) return true;
    runtime_initializer_registered_ = adamz_backup_register_runtime_initializer(
        this, &BackupRuntime::InitializeThunk) == 1;
    return runtime_initializer_registered_;
}

void BackupRuntime::UnregisterTwrpRuntimeInitializer() {
    if (!runtime_initializer_registered_) return;
    adamz_backup_unregister_runtime_initializer(this);
    runtime_initializer_registered_ = false;
}

int BackupRuntime::InitializeThunk(void* context) {
    if (context == nullptr) return ADAMZ_BACKUP_MOUNT_FAILED;
    return static_cast<BackupRuntime*>(context)->Initialize()
        ? ADAMZ_BACKUP_MOUNT_READY : ADAMZ_BACKUP_MOUNT_FAILED;
}

bool BackupRuntime::Initialize() {
    if (initialized_) return true;
    if ((mount_registration_ == nullptr && !resolver_.valid()) ||
        !coordinator_.RegisterTwrpStartupHook())
        return false;
    initialized_ = true;
    return true;
}

void BackupRuntime::Stop() {
    UnregisterTwrpRuntimeInitializer();
    coordinator_.Stop();
    initialized_ = false;
}

}  // namespace adamz::backup
