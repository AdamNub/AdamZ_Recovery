#pragma once

#include <string>
#include <vector>

#include "adamz/backup/backup_mount_lifecycle_adapter.h"

namespace adamz::backup {

// Owns the mount callback adapter and performs startup reconciliation for every
// currently mounted, allowlisted destination. Ready is published only after all
// required recovery calls succeed.
class BackupMountLifecycleStartupCoordinator final {
public:
    BackupMountLifecycleStartupCoordinator(
        StartupGatedBackupArchiveStore& archive,
        const ConfiguredBackupMountDestinationResolver& resolver)
        : resolver_(resolver), adapter_(archive, resolver) {}

    BackupMountLifecycleStartupCoordinator(
        const BackupMountLifecycleStartupCoordinator&) = delete;
    BackupMountLifecycleStartupCoordinator& operator=(
        const BackupMountLifecycleStartupCoordinator&) = delete;

    ~BackupMountLifecycleStartupCoordinator() { Stop(); }

    bool Start(const std::vector<std::string>& currently_mounted_mount_points);
    void Stop();
    bool ready() const { return ready_; }

private:
    const ConfiguredBackupMountDestinationResolver& resolver_;
    BackupMountLifecycleAdapter adapter_;
    std::vector<std::string> reconciled_mount_points_;
    bool ready_{false};
};

}  // namespace adamz::backup
