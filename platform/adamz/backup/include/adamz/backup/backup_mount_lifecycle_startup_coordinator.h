#pragma once

#include <exception>
#include <mutex>
#include <string>
#include <vector>

#include "adamz/backup/backup_mount_lifecycle_adapter.h"

namespace adamz::backup {

// Owns the mount callback adapter and reconciles the startup mount snapshot.
// It supports either an exact-match allowlist or a verified mount registrar.
// Ready is published only after all managed destinations recover successfully.
class BackupMountLifecycleStartupCoordinator final {
public:
    BackupMountLifecycleStartupCoordinator(
        StartupGatedBackupArchiveStore& archive,
        const ConfiguredBackupMountDestinationResolver& resolver,
        IBackupDestinationLifecycleParticipant* participant = nullptr,
        IBackupMountRegistrationLifecycle* registration = nullptr)
        : resolver_(resolver), adapter_(archive, resolver, participant, registration),
          registration_(registration) {}

    BackupMountLifecycleStartupCoordinator(
        const BackupMountLifecycleStartupCoordinator&) = delete;
    BackupMountLifecycleStartupCoordinator& operator=(
        const BackupMountLifecycleStartupCoordinator&) = delete;

    ~BackupMountLifecycleStartupCoordinator() {
        if (!Stop()) std::terminate();
    }

    bool RegisterTwrpStartupHook();
    bool UnregisterTwrpStartupHook();
    bool Start(const std::vector<std::string>& currently_mounted_mount_points);
    // False means a mounted destination remains pinned; retry Stop() and do
    // not destroy the runtime or its mount-provider dependencies meanwhile.
    bool Stop();
    bool ready() const;

private:
    const ConfiguredBackupMountDestinationResolver& resolver_;
    BackupMountLifecycleAdapter adapter_;
    std::vector<std::string> reconciled_mount_points_;
    bool ready_{false};
    bool startup_hook_registered_{false};
    IBackupMountRegistrationLifecycle* registration_{nullptr};
    mutable std::mutex state_mutex_;
    std::mutex hook_mutex_;
    static int StartupThunk(void* context, const char* const* mount_points, size_t count);
};

}  // namespace adamz::backup
