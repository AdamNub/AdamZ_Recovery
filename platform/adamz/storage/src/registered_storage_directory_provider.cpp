#include "adamz/storage/registered_storage_directory_provider.h"

#include <cerrno>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <new>

namespace adamz::storage {
namespace {

core::Error Invalid(const char* message) {
    return {core::ErrorCode::kInvalidArgument, message, "", false, false};
}
core::Error Missing() {
    return {core::ErrorCode::kTargetNotFound,
            "The requested storage location is not registered.", "", false, false};
}
core::Error IoFailure(const char* message) {
    return {core::ErrorCode::kIoFailure, message, "", true, false};
}
core::Error Busy() {
    return {core::ErrorCode::kResourceBusy,
            "The requested storage location is quiescing and no longer accepts opens.",
            "", false, false};
}
bool HasControl(const std::string& value) {
    for (unsigned char c : value) {
        if (c < 0x20 || c == 0x7f) return true;
    }
    return false;
}

}  // namespace

RegisteredStorageDirectoryProvider::~RegisteredStorageDirectoryProvider() {
    std::unique_lock<std::mutex> lock(mutex_);
    for (auto& item : registrations_) item.second.accepting = false;
    handles_drained_.wait(lock, [this] {
        return std::all_of(registrations_.begin(), registrations_.end(),
            [](const auto& item) { return item.second.active_handles == 0; });
    });
    for (const auto& item : registrations_) {
        if (item.second.directory_fd >= 0) close(item.second.directory_fd);
    }
    registrations_.clear();
}

bool RegisteredStorageDirectoryProvider::ValidLocation(
    const StorageLocation& location) {
    return !location.provider_id.empty() &&
           location.provider_id.size() <= 128 &&
           !location.opaque_location_id.empty() &&
           location.opaque_location_id.size() <= 256 &&
           !HasControl(location.provider_id) &&
           !HasControl(location.opaque_location_id);
}

core::Result<bool> RegisteredStorageDirectoryProvider::Register(
    const StorageLocation& location, int directory_fd,
    std::uint64_t mount_generation, StorageMountIdentity mount_identity) {
    if (!ValidLocation(location) || directory_fd < 0 || mount_generation == 0) {
        return core::Result<bool>::Failure(
            Invalid("A valid opaque location, directory descriptor and nonzero generation are required."));
    }
    if (!IsValidStorageMountIdentity(mount_identity)) {
        return core::Result<bool>::Failure(
            Invalid("Persistent mount identity must be complete and restart-stable, or entirely unknown."));
    }

    struct stat info {};
    if (fstat(directory_fd, &info) != 0) {
        return core::Result<bool>::Failure(IoFailure("Unable to inspect registered directory descriptor."));
    }
    if (!S_ISDIR(info.st_mode)) {
        return core::Result<bool>::Failure(
            Invalid("Only an already-open directory descriptor can be registered."));
    }
    const bool has_persistent_identity =
        !mount_identity.filesystem_identity.empty();
    if (has_persistent_identity) {
        if (identity_verifier_ == nullptr) {
            return core::Result<bool>::Failure(
                {core::ErrorCode::kUnsupportedCapability,
                 "Persistent mount identity requires a qualified platform verifier.",
                 "registered-storage-directory-provider", false, false});
        }
        core::Result<bool> verified = [&]() {
            try {
                return identity_verifier_->Verify(directory_fd, mount_identity);
            } catch (...) {
                return core::Result<bool>::Failure(
                    {core::ErrorCode::kInternalError,
                     "Platform mount identity verifier threw an exception.",
                     "registered-storage-directory-provider", false, false});
            }
        }();
        if (!verified.ok())
            return core::Result<bool>::Failure(verified.error());
        if (!verified.value()) {
            return core::Result<bool>::Failure(
                {core::ErrorCode::kPreconditionFailed,
                 "Platform verifier rejected persistent mount identity evidence.",
                 "registered-storage-directory-provider", false, false});
        }
    }

    LocationKey key;
    try {
        key = {location.provider_id, location.opaque_location_id};
    } catch (const std::bad_alloc&) {
        return core::Result<bool>::Failure(
            IoFailure("Unable to allocate the registered storage location key."));
    }

    const int retained_fd = fcntl(directory_fd, F_DUPFD_CLOEXEC, 0);
    if (retained_fd < 0) {
        return core::Result<bool>::Failure(IoFailure("Unable to retain registered directory descriptor."));
    }

    std::lock_guard<std::mutex> lock(mutex_);
    if (registrations_.find(key) != registrations_.end()) {
        close(retained_fd);
        return core::Result<bool>::Failure(
            {core::ErrorCode::kResourceBusy,
             "The storage location is already registered.", "", false, false});
    }
    const auto previous = last_generations_.find(key);
    if (previous != last_generations_.end() &&
        mount_generation <= previous->second) {
        close(retained_fd);
        return core::Result<bool>::Failure(
            {core::ErrorCode::kPreconditionFailed,
             "A remounted location must use a strictly newer generation.", "", false, false});
    }

    bool registration_inserted = false;
    try {
        const auto inserted = registrations_.emplace(
            key, Registration{retained_fd, mount_generation, 0, true,
                              std::move(mount_identity)});
        if (!inserted.second) {
            close(retained_fd);
            return core::Result<bool>::Failure(
                {core::ErrorCode::kResourceBusy,
                 "The storage location is already registered.", "", false, false});
        }
        registration_inserted = true;

        if (previous != last_generations_.end()) {
            previous->second = mount_generation;
        } else {
            last_generations_.emplace(key, mount_generation);
        }
    } catch (const std::bad_alloc&) {
        // Keep Register transactional even if either map allocation fails.
        // The registration owns no descriptor until this function returns.
        if (registration_inserted) registrations_.erase(key);
        close(retained_fd);
        return core::Result<bool>::Failure(
            IoFailure("Unable to retain the storage registration metadata."));
    }
    return core::Result<bool>::Success(true);
}

bool RegisteredStorageDirectoryProvider::Quiesce(
    const StorageLocation& location, std::uint64_t mount_generation,
    std::chrono::milliseconds timeout) {
    if (!ValidLocation(location) || mount_generation == 0 ||
        timeout <= std::chrono::milliseconds::zero()) return false;
    LocationKey key;
    try {
        key = {location.provider_id, location.opaque_location_id};
    } catch (const std::bad_alloc&) {
        return false;
    }
    std::unique_lock<std::mutex> lock(mutex_);
    const auto found = registrations_.find(key);
    if (found == registrations_.end() ||
        found->second.mount_generation != mount_generation) return false;
    found->second.accepting = false;
    if (!handles_drained_.wait_for(lock, timeout, [&] {
        const auto current = registrations_.find(key);
        return current == registrations_.end() ||
            current->second.mount_generation != mount_generation ||
            current->second.active_handles == 0;
    })) return false;
    const auto current = registrations_.find(key);
    return current != registrations_.end() &&
        current->second.mount_generation == mount_generation &&
        current->second.active_handles == 0;
}

bool RegisteredStorageDirectoryProvider::Unregister(
    const StorageLocation& location, std::chrono::milliseconds timeout) {
    if (!ValidLocation(location) || timeout <= std::chrono::milliseconds::zero())
        return false;
    LocationKey key;
    try {
        key = {location.provider_id, location.opaque_location_id};
    } catch (const std::bad_alloc&) {
        return false;
    }
    std::unique_lock<std::mutex> lock(mutex_);
    const auto found = registrations_.find(key);
    if (found == registrations_.end()) return false;
    const std::uint64_t generation = found->second.mount_generation;
    found->second.accepting = false;
    if (!handles_drained_.wait_for(lock, timeout, [&] {
        const auto current = registrations_.find(key);
        return current == registrations_.end() ||
            current->second.mount_generation != generation ||
            current->second.active_handles == 0;
    })) return false;
    const auto current = registrations_.find(key);
    if (current == registrations_.end() ||
        current->second.mount_generation != generation) return false;
    if (current->second.directory_fd >= 0) close(current->second.directory_fd);
    registrations_.erase(current);
    return true;
}

core::Result<StorageDirectoryHandle>
RegisteredStorageDirectoryProvider::OpenLocationDirectory(
    const StorageLocation& location) {
    if (!ValidLocation(location)) {
        return core::Result<StorageDirectoryHandle>::Failure(
            Invalid("A valid opaque storage location is required."));
    }
    LocationKey key;
    try {
        key = {location.provider_id, location.opaque_location_id};
    } catch (const std::bad_alloc&) {
        return core::Result<StorageDirectoryHandle>::Failure(
            IoFailure("Unable to allocate the storage location key."));
    }
    int caller_fd = -1;
    std::uint64_t generation = 0;
    StorageMountIdentity mount_identity;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        const auto found = registrations_.find(key);
        if (found == registrations_.end()) {
            return core::Result<StorageDirectoryHandle>::Failure(Missing());
        }
        if (!found->second.accepting) {
            return core::Result<StorageDirectoryHandle>::Failure(Busy());
        }

        caller_fd = fcntl(found->second.directory_fd, F_DUPFD_CLOEXEC, 0);
        if (caller_fd < 0) {
            return core::Result<StorageDirectoryHandle>::Failure(
                IoFailure("Unable to duplicate registered storage directory."));
        }
        struct stat info {};
        if (fstat(caller_fd, &info) != 0 || !S_ISDIR(info.st_mode)) {
            close(caller_fd);
            return core::Result<StorageDirectoryHandle>::Failure(
                IoFailure("Registered storage descriptor is no longer a directory."));
        }
        try {
            mount_identity = found->second.mount_identity;
        } catch (const std::bad_alloc&) {
            close(caller_fd);
            return core::Result<StorageDirectoryHandle>::Failure(
                IoFailure("Unable to copy verified storage identity evidence."));
        }
        generation = found->second.mount_generation;
        ++found->second.active_handles;
    }

    std::shared_ptr<void> lifetime;
    try {
        // shared_ptr invokes its supplied deleter if control-block allocation
        // fails. Keep the lease unarmed until construction succeeds so that
        // the explicit rollback below is the only decrement on that path.
        auto armed = std::make_shared<std::atomic<bool>>(false);
        lifetime = std::shared_ptr<void>(nullptr,
            [this, key, generation, armed](void*) {
                if (!armed->exchange(false)) return;
                std::lock_guard<std::mutex> lock(mutex_);
                const auto found = registrations_.find(key);
                if (found != registrations_.end() &&
                    found->second.mount_generation == generation &&
                    found->second.active_handles != 0) {
                    --found->second.active_handles;
                    if (found->second.active_handles == 0)
                        handles_drained_.notify_all();
                }
            });
        armed->store(true);
    } catch (const std::bad_alloc&) {
        close(caller_fd);
        std::lock_guard<std::mutex> lock(mutex_);
        const auto found = registrations_.find(key);
        if (found != registrations_.end() &&
            found->second.mount_generation == generation &&
            found->second.active_handles != 0) {
            --found->second.active_handles;
            if (found->second.active_handles == 0) handles_drained_.notify_all();
        }
        return core::Result<StorageDirectoryHandle>::Failure(
            IoFailure("Unable to allocate a storage operation lease."));
    }

    return core::Result<StorageDirectoryHandle>::Success(
        {caller_fd, generation, std::move(lifetime), std::move(mount_identity)});
}

}  // namespace adamz::storage
