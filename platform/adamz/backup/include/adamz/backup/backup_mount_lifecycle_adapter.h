#pragma once

#include <string>

#include "adamz/backup/backup_archive_startup_recovery.h"

namespace adamz::backup {

// Resolves only explicitly configured TWRP mount points to opaque destination
// references. Implementations must never return a raw filesystem path.
class IBackupMountDestinationResolver {
public:
    virtual ~IBackupMountDestinationResolver() = default;
    virtual bool ResolveOpaqueDestination(const std::string& mount_point,
                                          std::string* destination_reference) const = 0;
};

// Connects TWRP's C ABI mount notifications to the startup-gated archive store.
// Register only after the resolver and store are fully initialized.
class BackupMountLifecycleAdapter final {
public:
    BackupMountLifecycleAdapter(StartupGatedBackupArchiveStore& archive,
                                const IBackupMountDestinationResolver& resolver)
        : archive_(archive), resolver_(resolver) {}
    ~BackupMountLifecycleAdapter();

    BackupMountLifecycleAdapter(const BackupMountLifecycleAdapter&) = delete;
    BackupMountLifecycleAdapter& operator=(const BackupMountLifecycleAdapter&) = delete;

    bool Register();
    void Unregister();

private:
    static int MountThunk(void* context, const char* mount_point);
    static int UnmountThunk(void* context, const char* mount_point);
    int OnMount(const char* mount_point);
    int OnUnmount(const char* mount_point);

    StartupGatedBackupArchiveStore& archive_;
    const IBackupMountDestinationResolver& resolver_;
    bool registered_{false};
};

}  // namespace adamz::backup
