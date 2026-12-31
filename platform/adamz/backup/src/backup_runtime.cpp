#include "adamz/backup/backup_runtime.h"

#include "adamz/backup/backup_mount_lifecycle.h"

#include <exception>
#include <mutex>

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
    : archive_(locations, tokens, digests),
      recovery_(archive_),
      gated_archive_(archive_, recovery_),
      resolver_(destination_bindings),
      coordinator_(gated_archive_, resolver_, file_backup, mount_registration),
      service_(partitions, gated_archive_, digests, approvals, clock),
      mount_registration_(mount_registration) {}

BackupRuntime::~BackupRuntime() {
    if (!Stop()) std::terminate();
}

bool BackupRuntime::RegisterTwrpRuntimeInitializer() {
    std::lock_guard<std::mutex> lock(runtime_mutex_);
    if (stopping_) return false;
    if (runtime_initializer_registered_) return true;
    runtime_initializer_registered_ = adamz_backup_register_runtime_initializer(
        this, &BackupRuntime::InitializeThunk) == 1;
    return runtime_initializer_registered_;
}

bool BackupRuntime::UnregisterTwrpRuntimeInitializer() {
    {
        std::lock_guard<std::mutex> lock(runtime_mutex_);
        if (!runtime_initializer_registered_) return true;
    }
    // Drain initializer callbacks without holding runtime_mutex_: Initialize()
    // may already have acquired a callback lease and need the same mutex.
    if (adamz_backup_unregister_runtime_initializer(this) != 1) return false;
    std::lock_guard<std::mutex> lock(runtime_mutex_);
    runtime_initializer_registered_ = false;
    return true;
}

int BackupRuntime::InitializeThunk(void* context) {
    if (context == nullptr) return ADAMZ_BACKUP_MOUNT_FAILED;
    return static_cast<BackupRuntime*>(context)->Initialize()
        ? ADAMZ_BACKUP_MOUNT_READY : ADAMZ_BACKUP_MOUNT_FAILED;
}

bool BackupRuntime::Initialize() {
    std::lock_guard<std::mutex> lock(runtime_mutex_);
    if (stopping_) return false;
    if (initialized_) return true;
    if ((mount_registration_ == nullptr && !resolver_.valid()) ||
        !coordinator_.RegisterTwrpStartupHook())
        return false;
    initialized_ = true;
    return true;
}

bool BackupRuntime::Stop() {
    {
        std::lock_guard<std::mutex> lock(runtime_mutex_);
        stopping_ = true;
        initialized_ = false;
    }
    if (!UnregisterTwrpRuntimeInitializer()) return false;
    return coordinator_.Stop();
}

bool BackupRuntime::initialized() const {
    std::lock_guard<std::mutex> lock(runtime_mutex_);
    return initialized_;
}

bool BackupRuntime::ready() const {
    if (!initialized()) return false;
    return coordinator_.ready();
}

}  // namespace adamz::backup
