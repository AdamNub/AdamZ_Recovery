#pragma once

#include <cstdint>
#include <string>

#include "adamz/storage/filesystem_provider.h"

namespace adamz::storage {

struct ManagedMountInfo {
    std::string mount_id;
    std::string filesystem_type;
    MountState state{MountState::kUnknown};
    StorageHealth health{StorageHealth::kUnknown};
    std::uint64_t total_bytes{0};
    std::uint64_t available_bytes{0};
    std::uint64_t observed_at_unix_seconds{0};
    FilesystemProviderDescriptor provider;
};

class FilesystemManagementService {
public:
    FilesystemManagementService(const MountStateMonitor& mount_monitor,
                                const FilesystemProviderRegistry& providers);

    // Returns sanitized, provider-validated mount metadata. Opaque storage IDs
    // and host paths are intentionally not exposed.
    core::Result<ManagedMountInfo> InspectMount(
        const std::string& mount_id,
        const std::string& provider_id) const;

    // This facade admits only read-only operations on a currently reported
    // read-only mount; it does not create mount points or change mount state.
    // The observation is cached and must be refreshed by a trusted adapter.
    //
    //     // read-only mount. It does not execute filesystem I/O or mount syscalls.
    core::Result<bool> ValidateReadOnlyOperation(
        const std::string& mount_id,
        const std::string& provider_id,
        FilesystemOperation operation) const;

private:
    const MountStateMonitor& mount_monitor_;
    const FilesystemProviderRegistry& providers_;
};

}  // namespace adamz::storage
