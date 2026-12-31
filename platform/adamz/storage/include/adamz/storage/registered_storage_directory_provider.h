#pragma once

#include <chrono>
#include <condition_variable>
#include <map>
#include <mutex>
#include <string>
#include <utility>

#include "adamz/storage/posix_read_only_storage_provider.h"

namespace adamz::storage {

// Trusted mount brokers register already-open directory descriptors against
// opaque locations. The broker retains a CLOEXEC duplicate; callers never
// provide filesystem paths. Every mount incarnation must use a strictly
// increasing generation for that location. Returned handles carry leases;
// Quiesce blocks new opens and waits until all handle leases are released.
class RegisteredStorageDirectoryProvider final : public IStorageDirectoryProvider {
public:
    RegisteredStorageDirectoryProvider() = default;
    ~RegisteredStorageDirectoryProvider() override;

    RegisteredStorageDirectoryProvider(const RegisteredStorageDirectoryProvider&) = delete;
    RegisteredStorageDirectoryProvider& operator=(const RegisteredStorageDirectoryProvider&) = delete;

    core::Result<bool> Register(const StorageLocation& location,
                                int directory_fd,
                                std::uint64_t mount_generation,
                                StorageMountIdentity mount_identity = {});
    // Stops new opens and waits until every previously returned handle is
    // released. The mount adapter must call this after blocking new operations.
    bool Quiesce(const StorageLocation& location, std::uint64_t mount_generation,
                 std::chrono::milliseconds timeout = std::chrono::seconds(5));
    bool Unregister(const StorageLocation& location,
                    std::chrono::milliseconds timeout = std::chrono::seconds(5));
    core::Result<StorageDirectoryHandle> OpenLocationDirectory(
        const StorageLocation& location) override;

private:
    using LocationKey = std::pair<std::string, std::string>;
    struct Registration {
        int directory_fd{-1};
        std::uint64_t mount_generation{0};
        std::size_t active_handles{0};
        bool accepting{true};
        StorageMountIdentity mount_identity;
    };

    static bool ValidLocation(const StorageLocation& location);

    std::mutex mutex_;
    std::condition_variable handles_drained_;
    std::map<LocationKey, Registration> registrations_;
    std::map<LocationKey, std::uint64_t> last_generations_;
};

}  // namespace adamz::storage
