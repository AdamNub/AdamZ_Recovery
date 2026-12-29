#include "adamz/backup/backup_mount_lifecycle_startup_coordinator.h"

#include "adamz/backup/backup_mount_lifecycle.h"

namespace adamz::backup {

bool BackupMountLifecycleStartupCoordinator::Start(
    const std::vector<std::string>& currently_mounted_mount_points) {
    if (ready_) return true;
    if (!resolver_.valid() || !adapter_.Register()) return false;

    for (const auto& mount_point : currently_mounted_mount_points) {
        std::string destination_reference;
        if (!resolver_.ResolveOpaqueDestination(mount_point, &destination_reference))
            continue;
        const int result = adamz_backup_notify_mount_succeeded(mount_point.c_str());
        if (result != ADAMZ_BACKUP_MOUNT_READY) {
            for (const auto& recovered_mount : reconciled_mount_points_)
                adamz_backup_notify_unmount_started(recovered_mount.c_str());
            reconciled_mount_points_.clear();
            adapter_.Unregister();
            ready_ = false;
            return false;
        }
        reconciled_mount_points_.push_back(mount_point);
    }

    ready_ = true;
    return true;
}

void BackupMountLifecycleStartupCoordinator::Stop() {
    ready_ = false;
    for (const auto& mount_point : reconciled_mount_points_)
        adamz_backup_notify_unmount_started(mount_point.c_str());
    reconciled_mount_points_.clear();
    adapter_.Unregister();
}

}  // namespace adamz::backup
