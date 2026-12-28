#include <cassert>

#include "adamz/storage/filesystem_provider.h"

class FixtureFilesystem final : public adamz::storage::IFilesystemProvider {
public:
    adamz::core::Result<bool> ValidateMount(
        const adamz::storage::MountSnapshot& snapshot) const override {
        return adamz::core::Result<bool>::Success(
            snapshot.filesystem_type == "ext4");
    }
};

int main() {
    using namespace adamz::storage;
    FilesystemProviderRegistry registry;
    FixtureFilesystem provider;
    FilesystemProviderDescriptor descriptor{
        "fs.ext4.fixture", "ext4", "Fixture ext4", true, true, true, false, false, true};

    assert(registry.Register(descriptor, provider).ok());
    assert(!registry.Register(descriptor, provider).ok());
    assert(registry.List().size() == 1);
    assert(registry.Resolve("ext4", FilesystemOperation::kList).ok());
    assert(!registry.Resolve("ext4", FilesystemOperation::kWriteFile).ok());

    MountSnapshot mounted{
        "mount-1", {"local.files", "opaque-1"}, "ext4",
        MountState::kMountedReadOnly, StorageHealth::kHealthy,
        1000, 500, 100, ""};
    assert(registry.ValidateForOperation(
        "fs.ext4.fixture", mounted, FilesystemOperation::kList).ok());
    assert(!registry.ValidateForOperation(
        "fs.ext4.fixture", mounted, FilesystemOperation::kWriteFile).ok());

    auto wrong_type = mounted;
    wrong_type.filesystem_type = "f2fs";
    assert(!registry.ValidateForOperation(
        "fs.ext4.fixture", wrong_type, FilesystemOperation::kList).ok());

    auto unmounted = mounted;
    unmounted.state = MountState::kUnmounted;
    unmounted.total_bytes = 0;
    unmounted.available_bytes = 0;
    assert(!registry.ValidateForOperation(
        "fs.ext4.fixture", unmounted, FilesystemOperation::kList).ok());

    assert(!registry.ValidateForOperation(
        "fs.ext4.fixture", mounted, FilesystemOperation::kFormat).ok());
    assert(registry.Unregister("fs.ext4.fixture"));
    assert(registry.List().empty());
    return 0;
}
