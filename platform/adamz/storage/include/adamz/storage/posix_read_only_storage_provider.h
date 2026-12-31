#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <string>

#include "adamz/storage/storage.h"

namespace adamz::storage {

// Opens a fresh, trusted directory descriptor for an opaque storage location.
// The returned descriptor is owned by the caller. Implementations must bind
// the descriptor to current mount identity/state and must not accept raw paths.
// Filesystem identity evidence is deliberately separate from the
// process-local mount generation. A generation fences concurrent operations
// in one runtime; it is not stable across process restart or reboot.
struct StorageMountIdentity {
    // Opaque identity issued by a trusted platform adapter from qualified
    // filesystem/mount evidence. Empty means persistent identity is unknown.
    std::string filesystem_identity;
    std::uint64_t root_device_id{0};
    std::uint64_t root_inode_id{0};
    // True only when the adapter can re-establish the same filesystem identity
    // after process restart/reboot. Never infer this from mount_generation.
    bool stable_across_restart{false};
};

// Persistent identity is an all-or-nothing assertion. A provider may
// return the empty default when it cannot re-establish identity after restart;
// partial fields or a stability claim without all evidence are rejected.
inline bool IsValidStorageMountIdentity(const StorageMountIdentity& identity) {
    const bool empty = identity.filesystem_identity.empty() &&
        identity.root_device_id == 0 && identity.root_inode_id == 0 &&
        !identity.stable_across_restart;
    if (empty) return true;
    return identity.stable_across_restart &&
        !identity.filesystem_identity.empty() &&
        identity.filesystem_identity.size() <= 256 &&
        identity.root_device_id != 0 && identity.root_inode_id != 0;
}

struct StorageDirectoryHandle {
    int fd{-1};
    std::uint64_t mount_generation{0};
    // Keeps the broker's in-flight operation lease alive until the caller
    // has finished using the descriptor and destroys this handle.
    std::shared_ptr<void> lifetime;
    // Optional evidence. Existing providers may leave this unpopulated; any
    // operation requiring crash recovery across restart must fail closed then.
    StorageMountIdentity mount_identity;
};

class IStorageDirectoryProvider {
public:
    virtual ~IStorageDirectoryProvider() = default;
    // Returns a fresh descriptor and a nonzero generation that changes on
    // every mount/unmount lifecycle. The descriptor is owned by the caller.
    virtual core::Result<StorageDirectoryHandle> OpenLocationDirectory(
        const StorageLocation& location) = 0;
};

class IStorageOpaqueTokenProvider {
public:
    virtual ~IStorageOpaqueTokenProvider() = default;
    virtual core::Result<std::string> GenerateToken() = 0;
};

// Linux/Android CSPRNG-backed token source. Tokens contain no path information.
class PosixStorageOpaqueTokenProvider final : public IStorageOpaqueTokenProvider {
public:
    core::Result<std::string> GenerateToken() override;
};

struct PosixReadOnlyStorageLimits {
    std::size_t page_entries{128};
    std::size_t max_directory_entries{4096};
    std::size_t max_cached_references{8192};
    std::uint32_t max_read_bytes{1024U * 1024U};
};

// Read-only POSIX directory provider. It lists only regular files/directories,
// excludes symlinks and special files, and resolves entry IDs through a
// process-local token table. Copy and delete always fail closed.
class PosixReadOnlyStorageProvider final : public IStorageService {
public:
    PosixReadOnlyStorageProvider(std::string provider_id,
                                 IStorageDirectoryProvider& directories,
                                 IStorageOpaqueTokenProvider& tokens,
                                 PosixReadOnlyStorageLimits limits = {});

    core::Result<StoragePage> List(
        const StorageLocation& location, const std::string& page_token = {}) override;
    core::Result<StorageEntry> Stat(
        const StorageLocation& location, const std::string& opaque_entry_id) override;
    core::Result<StorageReadBuffer> Read(
        const StorageLocation& location, const std::string& opaque_entry_id,
        std::uint64_t offset, std::uint32_t length) override;
    core::Result<bool> Copy(
        const StorageLocation& source, const std::string& source_entry_id,
        const StorageLocation& destination, const std::string& destination_name,
        const std::string& authorization_reference) override;
    core::Result<bool> Delete(
        const StorageLocation& location, const std::string& opaque_entry_id,
        const std::string& authorization_reference) override;

private:
    struct EntryReference {
        std::string location_id;
        std::uint64_t mount_generation{0};
        std::uint64_t device_id{0};
        std::uint64_t inode_id{0};
        std::string name;
    };
    struct PageReference {
        std::string location_id;
        std::uint64_t mount_generation{0};
        std::string after_name;
    };

    bool ValidLocation(const StorageLocation& location) const;
    static bool ValidName(const std::string& name);
    static bool ValidToken(const std::string& token);
    core::Result<StorageDirectoryHandle> OpenDirectory(const StorageLocation& location) const;
    core::Result<std::string> NewToken() const;

    std::string provider_id_;
    IStorageDirectoryProvider& directories_;
    IStorageOpaqueTokenProvider& tokens_;
    PosixReadOnlyStorageLimits limits_;
    std::mutex mutex_;
    std::map<std::string, EntryReference> entry_references_;
    std::map<std::string, PageReference> page_references_;
};

}  // namespace adamz::storage
