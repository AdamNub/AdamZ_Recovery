#pragma once

#include <chrono>
#include <condition_variable>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <utility>

#include "adamz/storage/posix_read_only_storage_provider.h"

namespace adamz::storage {

class IStorageMountIdentityVerifier {
public:
    virtual ~IStorageMountIdentityVerifier() = default;
    virtual core::Result<bool> Verify(
        int directory_fd, const StorageMountIdentity& identity) const = 0;
};

class RegisteredStorageDirectoryProvider final : public IStorageDirectoryProvider {
public:
    explicit RegisteredStorageDirectoryProvider(
        const IStorageMountIdentityVerifier* identity_verifier = nullptr);
    ~RegisteredStorageDirectoryProvider() override;

    RegisteredStorageDirectoryProvider(const RegisteredStorageDirectoryProvider&) = delete;
    RegisteredStorageDirectoryProvider& operator=(const RegisteredStorageDirectoryProvider&) = delete;

    core::Result<bool> Register(const StorageLocation& location,
                                int directory_fd,
                                std::uint64_t mount_generation,
                                StorageMountIdentity mount_identity = {});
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
    struct State {
        std::mutex mutex;
        std::condition_variable handles_drained;
        std::map<LocationKey, Registration> registrations;
        std::map<LocationKey, std::uint64_t> last_generations;
    };

    static bool ValidLocation(const StorageLocation& location);

    const IStorageMountIdentityVerifier* identity_verifier_{nullptr};
    // Operation leases retain this state independently of the provider object.
    // This prevents lease destruction from dereferencing a destroyed provider.
    std::shared_ptr<State> state_;
};

}  // namespace adamz::storage
