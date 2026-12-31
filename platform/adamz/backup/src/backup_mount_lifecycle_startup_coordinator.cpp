#include "adamz/backup/backup_mount_lifecycle_startup_coordinator.h"

#include "adamz/backup/backup_mount_lifecycle.h"

#include <mutex>
#include <vector>

namespace adamz::backup {

bool BackupMountLifecycleStartupCoordinator::RegisterTwrpStartupHook() {
    std::lock_guard<std::mutex> lock(hook_mutex_);
    if (startup_hook_registered_) return true;
    startup_hook_registered_ = adamz_backup_register_recovery_startup(
        this, &BackupMountLifecycleStartupCoordinator::StartupThunk) == 1;
    return startup_hook_registered_;
}

bool BackupMountLifecycleStartupCoordinator::UnregisterTwrpStartupHook() {
    {
        std::lock_guard<std::mutex> lock(hook_mutex_);
        if (!startup_hook_registered_) return true;
    }
    // Preserve the registration flag until every callback lease is drained.
    if (adamz_backup_unregister_recovery_startup(this) != 1) return false;
    std::lock_guard<std::mutex> lock(hook_mutex_);
    startup_hook_registered_ = false;
    return true;
}

int BackupMountLifecycleStartupCoordinator::StartupThunk(
    void* context, const char* const* mount_points, size_t count) {
    if (context == nullptr || (mount_points == nullptr && count != 0) || count > 128)
        return ADAMZ_BACKUP_MOUNT_FAILED;
    try {
        std::vector<std::string> mounted;
        mounted.reserve(count);
        for (size_t i = 0; i < count; ++i) {
            if (mount_points[i] == nullptr) return ADAMZ_BACKUP_MOUNT_FAILED;
            mounted.emplace_back(mount_points[i]);
        }
        return static_cast<BackupMountLifecycleStartupCoordinator*>(context)->Start(mounted)
            ? ADAMZ_BACKUP_MOUNT_READY : ADAMZ_BACKUP_MOUNT_FAILED;
    } catch (...) {
        // This is a C ABI callback: no C++ exception, including allocation
        // failures while copying TWRP's mount snapshot, may cross the boundary.
        return ADAMZ_BACKUP_MOUNT_FAILED;
    }
}

bool BackupMountLifecycleStartupCoordinator::Start(
    const std::vector<std::string>& currently_mounted_mount_points) {
    try {
        std::lock_guard<std::mutex> lock(state_mutex_);
        if (ready_) return true;
        if ((registration_ == nullptr && !resolver_.valid()) || !adapter_.Register())
            return false;

        for (const auto& mount_point : currently_mounted_mount_points) {
            if (registration_ == nullptr) {
                std::string destination_reference;
                if (!resolver_.ResolveOpaqueDestination(mount_point, &destination_reference))
                    continue;
            }
            const int result = adamz_backup_notify_mount_succeeded(mount_point.c_str());
            if (result == ADAMZ_BACKUP_MOUNT_NOT_HANDLED && registration_ != nullptr)
                continue;
            if (result != ADAMZ_BACKUP_MOUNT_READY) {
                reconciled_mount_points_.clear();
                adapter_.Shutdown();
                ready_ = false;
                return false;
            }
            reconciled_mount_points_.push_back(mount_point);
        }

        ready_ = true;
        return true;
    } catch (...) {
        // Start is also callable directly by recovery ports, not only through
        // the C startup bridge. Keep its bool contract fail-closed on allocation
        // or adapter exceptions, and best-effort detach partially registered
        // mount callbacks before reporting failure.
        try {
            adapter_.Shutdown();
        } catch (...) {
        }
        try {
            std::lock_guard<std::mutex> lock(state_mutex_);
            ready_ = false;
            reconciled_mount_points_.clear();
        } catch (...) {
        }
        return false;
    }
}

bool BackupMountLifecycleStartupCoordinator::Stop() {
    // Never wait for a startup callback while holding state_mutex_: Start()
    // runs inside that callback and must be allowed to finish.
    if (!UnregisterTwrpStartupHook()) return false;
    std::lock_guard<std::mutex> lock(state_mutex_);
    ready_ = false;
    reconciled_mount_points_.clear();
    return adapter_.Shutdown();
}

bool BackupMountLifecycleStartupCoordinator::ready() const {
    std::lock_guard<std::mutex> lock(state_mutex_);
    return ready_;
}

}  // namespace adamz::backup
