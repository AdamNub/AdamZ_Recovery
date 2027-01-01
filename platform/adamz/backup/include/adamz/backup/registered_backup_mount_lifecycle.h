#pragma once

#include <chrono>
#include <cstdint>
#include <map>
#include <mutex>
#include <string>

#include "adamz/backup/backup_mount_lifecycle_adapter.h"
#include "adamz/backup/registered_backup_archive_location_provider.h"
#include "adamz/storage/registered_storage_directory_provider.h"

namespace adamz::backup {

// A device adapter may return this only after verifying that directory_fd is
// the root of the requested mounted filesystem (not merely an arbitrary path).
// The descriptor is owned by the caller and is duplicated by the broker.
struct VerifiedBackupMount {
    storage::StorageLocation location;
    int directory_fd{-1};
    std::uint64_t mount_generation{0};
    // Optional persistent evidence. Populate only from independently
    // qualified platform filesystem/mount identity checks; never derive it
    // from the process-local mount generation.
    storage::StorageMountIdentity mount_identity;
};

class IBackupVerifiedMountSource {
public:
    virtual ~IBackupVerifiedMountSource() = default;
    // Return kTargetNotFound for unrelated mount points. For a managed mount,
    // verify the exact mounted filesystem and return its trusted root FD,
    // opaque location and monotonic generation; never infer trust from path
    // syntax alone. Once the device partition reader is ready, reopen its
    // shared PartitionReadOperationGate before reporting successful acquisition.
    // The gate must be the same instance injected into the backup partition source.
    // Acquisition must be exception-safe: if it throws, it must undo any gate
    // reopening before propagating the exception. If it returns a descriptor
    // but the universal broker later rejects the identity, QuiesceVerifiedMount
    // must still be able to close/drain that acquisition using mount_point,
    // even when the returned location or generation is malformed.
    virtual core::Result<VerifiedBackupMount> AcquireVerifiedMount(
        const std::string& mount_point) = 0;

    // Must be idempotent and bounded by timeout. Stop admitting new device/source
    // operations for this mount incarnation and drain those operations. If this
    // mount owns the backup partition reader, call
    // VerifiedCatalogBackupPartitionSource::CloseAndDrainReads() on the exact
    // shared gate before returning success. This is deliberately separate from
    // the destination-scoped archive broker drain below. Broker descriptor leases
    // are drained later, after archive transactions have been invalidated. Return
    // failure on timeout so TWRP refuses the unmount; never release the region
    // reader or its block-device handles while the gate has active leases.
    // This operation is also the rollback path for an acquired mount whose
    // broker registration or identity validation failed before a destination
    // reference could be issued.
    virtual core::Result<bool> QuiesceVerifiedMount(
        const std::string& mount_point,
        const storage::StorageLocation& location,
        std::uint64_t mount_generation,
        std::chrono::milliseconds timeout) = 0;
};

// Universal bridge from TWRP mount events to the trusted descriptor broker.
// Device-specific identity verification stays inside IBackupVerifiedMountSource.
class RegisteredBackupMountLifecycle final
    : public IBackupMountRegistrationLifecycle {
public:
    RegisteredBackupMountLifecycle(
        IBackupVerifiedMountSource& source,
        storage::RegisteredStorageDirectoryProvider& directories,
        RegisteredBackupArchiveLocationProvider& archive_locations,
        std::chrono::milliseconds quiesce_timeout = std::chrono::seconds(5))
        : source_(source), directories_(directories),
          archive_locations_(archive_locations),
          quiesce_timeout_(quiesce_timeout) {}

    core::Result<std::string> RegisterVerifiedMount(
        const std::string& mount_point) override;
    core::Result<bool> PrepareUnmount(
        const std::string& mount_point,
        std::string* destination_reference) override;
    core::Result<bool> QuiesceMount(
        const std::string& mount_point,
        const std::string& destination_reference) override;
    core::Result<bool> ReleaseMount(
        const std::string& mount_point,
        const std::string& destination_reference) override;

private:
    struct Registration {
        storage::StorageLocation location;
        std::uint64_t generation{0};
        std::string destination_reference;
        bool source_quiesced{false};
        bool broker_registered{false};
        bool broker_quiesced{false};
    };

    IBackupVerifiedMountSource& source_;
    storage::RegisteredStorageDirectoryProvider& directories_;
    RegisteredBackupArchiveLocationProvider& archive_locations_;
    std::chrono::milliseconds quiesce_timeout_;
    std::mutex mutex_;
    std::map<std::string, Registration> registrations_;
};

}  // namespace adamz::backup
