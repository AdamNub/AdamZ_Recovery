#include <cassert>

#include "adamz/storage/filesystem_management_service.h"

class FixtureFilesystem final : public adamz::storage::IFilesystemProvider {
public:
    bool accept_mount{true};
    adamz::core::Result<bool> ValidateMount(
        const adamz::storage::MountSnapshot& snapshot) const override {
        return adamz::core::Result<bool>::Success(
            accept_mount && snapshot.filesystem_type == "ext4" &&
            !snapshot.location.opaque_location_id.empty());
    }
};

int main() {
    using namespace adamz::storage;
    MountStateMonitor monitor;
    FilesystemProviderRegistry registry;
    FixtureFilesystem provider;
    FilesystemProviderDescriptor descriptor{
        "fs.ext4.readonly", "ext4", "Read-only ext4", true, true, true,
        false, false, true};
    assert(registry.Register(descriptor, provider).ok());

    MountSnapshot mounted{
        "userdata", {"local.block", "opaque-block-42"}, "ext4",
        MountState::kMountedReadOnly, StorageHealth::kHealthy,
        4096, 2048, 1000, ""};
    assert(monitor.Update(mounted).ok());

    FilesystemManagementService service(monitor, registry);
    auto info = service.InspectMount("userdata", "fs.ext4.readonly");
    assert(info.ok());
    assert(info.value().filesystem_type == "ext4");
    assert(info.value().state == MountState::kMountedReadOnly);
    assert(info.value().available_bytes == 2048);
    assert(info.value().provider.provider_id == "fs.ext4.readonly");
    // Public report deliberately has no opaque block-location field.
    assert(service.ValidateReadOnlyOperation(
        "userdata", "fs.ext4.readonly", FilesystemOperation::kList).ok());
    assert(service.ValidateReadOnlyOperation(
        "userdata", "fs.ext4.readonly", FilesystemOperation::kReadMetadata).ok());
    assert(service.ValidateReadOnlyOperation(
        "userdata", "fs.ext4.readonly", FilesystemOperation::kReadFile).ok());
    provider.accept_mount = false;
    assert(!service.ValidateReadOnlyOperation(
        "userdata", "fs.ext4.readonly", FilesystemOperation::kList).ok());
    provider.accept_mount = true;
    assert(!service.ValidateReadOnlyOperation(
        "userdata", "fs.ext4.readonly", FilesystemOperation::kWriteFile).ok());
    assert(!service.ValidateReadOnlyOperation(
        "userdata", "fs.ext4.readonly", FilesystemOperation::kFormat).ok());
    assert(!service.InspectMount("userdata", "missing.provider").ok());
    assert(!service.InspectMount("userdata", "fs.other").ok());

    auto read_write = mounted;
    read_write.state = MountState::kMountedReadWrite;
    read_write.observed_at_unix_seconds = 1001;
    assert(monitor.Update(read_write).ok());
    assert(!service.ValidateReadOnlyOperation(
        "userdata", "fs.ext4.readonly", FilesystemOperation::kList).ok());

    auto unmounted = read_write;
    unmounted.state = MountState::kUnmounted;
    unmounted.total_bytes = 0;
    unmounted.available_bytes = 0;
    unmounted.observed_at_unix_seconds = 1002;
    assert(monitor.Update(unmounted).ok());
    assert(!service.ValidateReadOnlyOperation(
        "userdata", "fs.ext4.readonly", FilesystemOperation::kReadFile).ok());
    return 0;
}
