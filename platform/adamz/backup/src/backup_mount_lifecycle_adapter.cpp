#include "adamz/backup/backup_mount_lifecycle_adapter.h"

#include "adamz/backup/backup_mount_lifecycle.h"

namespace adamz::backup {

BackupMountLifecycleAdapter::~BackupMountLifecycleAdapter() {
    Unregister();
}

bool BackupMountLifecycleAdapter::Register() {
    if (registered_) return true;
    const AdamzBackupMountLifecycleCallbacks callbacks{
        ADAMZ_BACKUP_MOUNT_LIFECYCLE_ABI,
        this,
        &BackupMountLifecycleAdapter::MountThunk,
        &BackupMountLifecycleAdapter::UnmountThunk,
    };
    registered_ = adamz_backup_register_mount_lifecycle(&callbacks) == 1;
    return registered_;
}

void BackupMountLifecycleAdapter::Unregister() {
    if (!registered_) return;
    adamz_backup_unregister_mount_lifecycle(this);
    registered_ = false;
}

int BackupMountLifecycleAdapter::MountThunk(void* context, const char* mount_point) {
    if (context == nullptr) return ADAMZ_BACKUP_MOUNT_FAILED;
    return static_cast<BackupMountLifecycleAdapter*>(context)->OnMount(mount_point);
}

int BackupMountLifecycleAdapter::UnmountThunk(void* context, const char* mount_point) {
    if (context == nullptr) return ADAMZ_BACKUP_MOUNT_FAILED;
    return static_cast<BackupMountLifecycleAdapter*>(context)->OnUnmount(mount_point);
}

int BackupMountLifecycleAdapter::OnMount(const char* mount_point) {
    if (mount_point == nullptr) return ADAMZ_BACKUP_MOUNT_FAILED;
    std::string destination_reference;
    if (!resolver_.ResolveOpaqueDestination(mount_point, &destination_reference))
        return ADAMZ_BACKUP_MOUNT_NOT_HANDLED;
    const auto recovered = archive_.RecoverDestination(destination_reference);
    return recovered.ok() ? ADAMZ_BACKUP_MOUNT_READY : ADAMZ_BACKUP_MOUNT_FAILED;
}

int BackupMountLifecycleAdapter::OnUnmount(const char* mount_point) {
    if (mount_point == nullptr) return ADAMZ_BACKUP_MOUNT_FAILED;
    std::string destination_reference;
    if (!resolver_.ResolveOpaqueDestination(mount_point, &destination_reference))
        return ADAMZ_BACKUP_MOUNT_NOT_HANDLED;
    const auto invalidated = archive_.InvalidateDestination(destination_reference);
    return invalidated.ok() ? ADAMZ_BACKUP_MOUNT_READY : ADAMZ_BACKUP_MOUNT_FAILED;
}

}  // namespace adamz::backup
