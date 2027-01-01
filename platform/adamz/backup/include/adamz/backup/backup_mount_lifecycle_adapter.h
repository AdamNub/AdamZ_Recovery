#pragma once

#include <map>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include "adamz/backup/backup_archive_startup_recovery.h"
#include "adamz/backup/backup_destination_lifecycle_participant.h"
#include "adamz/core/types.h"

namespace adamz::backup {

// Resolves only explicitly configured TWRP mount points to opaque destination
// references. Implementations must never return a raw filesystem path.
class IBackupMountDestinationResolver {
public:
    virtual ~IBackupMountDestinationResolver() = default;
    virtual bool ResolveOpaqueDestination(const std::string& mount_point,
                                          std::string* destination_reference) const = 0;
};

// Optional production registration path. Implementations must acquire a verified
// directory descriptor for the exact mounted filesystem, register it with a
// generation-bound opaque location, and quiesce all operations before release.
// PrepareUnmount must block new operations and wait for existing descriptor users.
class IBackupMountRegistrationLifecycle {
public:
    virtual ~IBackupMountRegistrationLifecycle() = default;
    virtual core::Result<std::string> RegisterVerifiedMount(
        const std::string& mount_point) = 0;
    virtual core::Result<bool> PrepareUnmount(
        const std::string& mount_point, std::string* destination_reference) = 0;
    // Called only after archive and participant admission has been invalidated;
    // blocks broker opens and drains every leased directory descriptor.
    virtual core::Result<bool> QuiesceMount(
        const std::string& mount_point, const std::string& destination_reference) = 0;
    virtual core::Result<bool> ReleaseMount(
        const std::string& mount_point, const std::string& destination_reference) = 0;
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
                                IBackupDestinationLifecycleParticipant* participant = nullptr,
                                IBackupMountRegistrationLifecycle* registration = nullptr)
        : archive_(archive), resolver_(resolver), participant_(participant),
          registration_(registration) {}
    ~BackupMountLifecycleAdapter();

    BackupMountLifecycleAdapter(const BackupMountLifecycleAdapter&) = delete;
    BackupMountLifecycleAdapter& operator=(const BackupMountLifecycleAdapter&) = delete;

    bool Register();
    // Safe alias for Shutdown(); false keeps callbacks installed if a drain fails.
    bool Unregister();
    // Blocks new mounts, drains every admitted destination, then unregisters
    // callbacks. On failure callbacks remain installed to keep unmounts guarded.
    // False means a mounted destination remains pinned; retain this adapter
    // and retry before destroying its dependencies.
    bool Shutdown();

private:
    static int MountThunk(void* context, const char* mount_point);
    static int UnmountThunk(void* context, const char* mount_point);
    int OnMount(const char* mount_point);
    int OnUnmount(const char* mount_point);
    // Called with callback_mutex_ held; shared by mount rollback and unmount.
    int OnUnmountLocked(const std::string& mount_point);
    bool DetachCallbacks();

    StartupGatedBackupArchiveStore& archive_;
    const IBackupMountDestinationResolver& resolver_;
    IBackupDestinationLifecycleParticipant* participant_{nullptr};
    IBackupMountRegistrationLifecycle* registration_{nullptr};
    std::mutex callback_mutex_;
    std::mutex registration_mutex_;
    bool registered_{false};
    bool shutting_down_{false};
    struct ActiveMount {
        std::string destination_reference;
        bool ready{false};
        bool participant_unmounted{false};
        bool archive_invalidated{false};
    };
    // Includes pending mounts whose rollback could not be completed, so Stop()
    // can retry cleanup instead of losing their trusted registration.
    std::map<std::string, ActiveMount> active_mounts_;
};

}  // namespace adamz::backup
