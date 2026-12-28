#include "adamz/storage/filesystem_management_service.h"

#include <utility>

namespace adamz::storage {
namespace {
core::Error Invalid(const std::string& message) {
    return core::Error{core::ErrorCode::kInvalidArgument, message, "", false, false};
}
core::Error Denied(const std::string& message) {
    return core::Error{core::ErrorCode::kPolicyDenied, message, "", false, false};
}
bool IsReadOnlyOperation(FilesystemOperation operation) {
    return operation == FilesystemOperation::kList ||
           operation == FilesystemOperation::kReadMetadata ||
           operation == FilesystemOperation::kReadFile;
}
}  // namespace

FilesystemManagementService::FilesystemManagementService(
    const MountStateMonitor& mount_monitor,
    const FilesystemProviderRegistry& providers)
    : mount_monitor_(mount_monitor), providers_(providers) {}

core::Result<ManagedMountInfo> FilesystemManagementService::InspectMount(
    const std::string& mount_id, const std::string& provider_id) const {
    if (mount_id.empty() || mount_id.size() > 256 ||
        provider_id.empty() || provider_id.size() > 128) {
        return core::Result<ManagedMountInfo>::Failure(
            Invalid("A bounded mount ID and filesystem provider ID are required."));
    }
    auto snapshot = mount_monitor_.Get(mount_id);
    if (!snapshot.ok()) {
        return core::Result<ManagedMountInfo>::Failure(snapshot.error());
    }
    auto descriptor = providers_.Describe(provider_id);
    if (!descriptor.ok()) {
        return core::Result<ManagedMountInfo>::Failure(descriptor.error());
    }
    if (descriptor.value().filesystem_type != snapshot.value().filesystem_type) {
        return core::Result<ManagedMountInfo>::Failure(
            Denied("Filesystem provider does not match the observed mount type."));
    }

    ManagedMountInfo info;
    info.mount_id = snapshot.value().mount_id;
    info.filesystem_type = snapshot.value().filesystem_type;
    info.state = snapshot.value().state;
    info.health = snapshot.value().health;
    info.total_bytes = snapshot.value().total_bytes;
    info.available_bytes = snapshot.value().available_bytes;
    info.observed_at_unix_seconds = snapshot.value().observed_at_unix_seconds;
    info.provider = descriptor.value();
    return core::Result<ManagedMountInfo>::Success(std::move(info));
}

core::Result<bool> FilesystemManagementService::ValidateReadOnlyOperation(
    const std::string& mount_id, const std::string& provider_id,
    FilesystemOperation operation) const {
    if (!IsReadOnlyOperation(operation)) {
        return core::Result<bool>::Failure(
            Denied("This service exposes no write, delete, or format operation."));
    }
    auto snapshot = mount_monitor_.Get(mount_id);
    if (!snapshot.ok()) return core::Result<bool>::Failure(snapshot.error());
    if (snapshot.value().state != MountState::kMountedReadOnly) {
        return core::Result<bool>::Failure(
            Denied("Filesystem access requires a currently reported read-only mount."));
    }
    auto validation = providers_.ValidateForOperation(
        provider_id, snapshot.value(), operation);
    if (!validation.ok()) return validation;
    if (!validation.value()) {
        return core::Result<bool>::Failure(
            Denied("Filesystem provider rejected the observed mount."));
    }
    return core::Result<bool>::Success(true);
}

}  // namespace adamz::storage
