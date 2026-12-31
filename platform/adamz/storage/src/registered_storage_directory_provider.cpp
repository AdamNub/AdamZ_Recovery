#include "adamz/storage/registered_storage_directory_provider.h"

#include <cerrno>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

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
bool HasControl(const std::string& value) {
    for (unsigned char c : value) {
        if (c < 0x20 || c == 0x7f) return true;
    }
    return false;
}

}  // namespace

RegisteredStorageDirectoryProvider::~RegisteredStorageDirectoryProvider() {
    std::lock_guard<std::mutex> lock(mutex_);
    for (const auto& item : registrations_) {
        if (item.second.directory_fd >= 0) close(item.second.directory_fd);
    }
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
    std::uint64_t mount_generation) {
    if (!ValidLocation(location) || directory_fd < 0 || mount_generation == 0) {
        return core::Result<bool>::Failure(
            Invalid("A valid opaque location, directory descriptor and nonzero generation are required."));
    }

    struct stat info {};
    if (fstat(directory_fd, &info) != 0) {
        return core::Result<bool>::Failure(IoFailure("Unable to inspect registered directory descriptor."));
    }
    if (!S_ISDIR(info.st_mode)) {
        return core::Result<bool>::Failure(
            Invalid("Only an already-open directory descriptor can be registered."));
    }

    const int retained_fd = fcntl(directory_fd, F_DUPFD_CLOEXEC, 0);
    if (retained_fd < 0) {
        return core::Result<bool>::Failure(IoFailure("Unable to retain registered directory descriptor."));
    }

    const LocationKey key{location.provider_id, location.opaque_location_id};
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

    registrations_.emplace(key, Registration{retained_fd, mount_generation});
    last_generations_[key] = mount_generation;
    return core::Result<bool>::Success(true);
}

bool RegisteredStorageDirectoryProvider::Unregister(
    const StorageLocation& location) {
    if (!ValidLocation(location)) return false;
    const LocationKey key{location.provider_id, location.opaque_location_id};
    std::lock_guard<std::mutex> lock(mutex_);
    const auto found = registrations_.find(key);
    if (found == registrations_.end()) return false;
    close(found->second.directory_fd);
    registrations_.erase(found);
    return true;
}

core::Result<StorageDirectoryHandle>
RegisteredStorageDirectoryProvider::OpenLocationDirectory(
    const StorageLocation& location) {
    if (!ValidLocation(location)) {
        return core::Result<StorageDirectoryHandle>::Failure(
            Invalid("A valid opaque storage location is required."));
    }
    const LocationKey key{location.provider_id, location.opaque_location_id};
    std::lock_guard<std::mutex> lock(mutex_);
    const auto found = registrations_.find(key);
    if (found == registrations_.end()) {
        return core::Result<StorageDirectoryHandle>::Failure(Missing());
    }

    const int caller_fd = fcntl(found->second.directory_fd, F_DUPFD_CLOEXEC, 0);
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
    return core::Result<StorageDirectoryHandle>::Success(
        {caller_fd, found->second.mount_generation});
}

}  // namespace adamz::storage
