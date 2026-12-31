#pragma once

#include <map>
#include <string>
#include <utility>
#include <vector>

#include "adamz/backup/backup_archive_startup_recovery.h"
#include "adamz/backup/backup_destination_lifecycle_participant.h"

namespace adamz::backup {

// Resolves only explicitly configured TWRP mount points to opaque destination
// references. Implementations must never return a raw filesystem path.
class IBackupMountDestinationResolver {
public:
    virtual ~IBackupMountDestinationResolver() = default;
    virtual bool ResolveOpaqueDestination(const std::string& mount_point,
                                          std::string* destination_reference) const = 0;
};

// Immutable exact-match allowlist for mount-to-destination mapping.
// Invalid or duplicate entries invalidate the entire configuration.
class ConfiguredBackupMountDestinationResolver final
    : public IBackupMountDestinationResolver {
public:
    using Binding = std::pair<std::string, std::string>;
    explicit ConfiguredBackupMountDestinationResolver(const std::vector<Binding>& bindings);
    bool ResolveOpaqueDestination(const std::string& mount_point,
                                  std::string* destination_reference) const override;
    bool valid() const { return valid_; }
private:
    std::map<std::string, std::string> destinations_;
    bool valid_{true};
};

// Connects TWRP's C ABI mount notifications to the startup-gated archive store.
// Register only after the resolver and store are fully initialized.
class BackupMountLifecycleAdapter final {
public:
    BackupMountLifecycleAdapter(StartupGatedBackupArchiveStore& archive,
                                const IBackupMountDestinationResolver& resolver,
                                IBackupDestinationLifecycleParticipant* participant = nullptr)
        : archive_(archive), resolver_(resolver), participant_(participant) {}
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
    IBackupDestinationLifecycleParticipant* participant_{nullptr};
    bool registered_{false};
};

}  // namespace adamz::backup
