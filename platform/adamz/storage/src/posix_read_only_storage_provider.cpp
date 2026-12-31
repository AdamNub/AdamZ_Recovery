#include "adamz/storage/posix_read_only_storage_provider.h"

#include <dirent.h>
#include <fcntl.h>
#include <sys/random.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <iterator>
#include <limits>
#include <utility>
#include <vector>

namespace adamz::storage {
namespace {
class ScopedFd {
public:
    explicit ScopedFd(int fd = -1) noexcept : fd_(fd) {}
    ~ScopedFd() { if (fd_ >= 0) close(fd_); }
    ScopedFd(const ScopedFd&) = delete;
    ScopedFd& operator=(const ScopedFd&) = delete;
    int get() const noexcept { return fd_; }
    int release() noexcept { const int fd = fd_; fd_ = -1; return fd; }
private:
    int fd_;
};

core::Error Invalid(const std::string& message) {
    return {core::ErrorCode::kInvalidArgument, message, {}, false, false};
}
core::Error Denied(const std::string& message) {
    return {core::ErrorCode::kPolicyDenied, message, {}, false, false};
}
core::Error Missing(const std::string& message) {
    return {core::ErrorCode::kTargetNotFound, message, {}, false, false};
}
core::Error Io(const std::string& message) {
    return {core::ErrorCode::kIoFailure, message, {}, true, false};
}
core::Error Busy(const std::string& message) {
    return {core::ErrorCode::kResourceBusy, message, {}, true, false};
}
bool IsSupportedNode(const struct stat& info) {
    return S_ISREG(info.st_mode) || S_ISDIR(info.st_mode);
}
bool SameFileVersion(const struct stat& before, const struct stat& after) {
    return before.st_dev == after.st_dev && before.st_ino == after.st_ino &&
        before.st_size == after.st_size &&
        before.st_mtim.tv_sec == after.st_mtim.tv_sec &&
        before.st_mtim.tv_nsec == after.st_mtim.tv_nsec &&
        before.st_ctim.tv_sec == after.st_ctim.tv_sec &&
        before.st_ctim.tv_nsec == after.st_ctim.tv_nsec;
}
StorageEntry MakeEntry(const std::string& id, const std::string& name,
                       const struct stat& info) {
    StorageEntry entry;
    entry.opaque_entry_id = id;
    entry.display_name = name;
    entry.size_bytes = S_ISREG(info.st_mode) && info.st_size > 0
        ? static_cast<std::uint64_t>(info.st_size) : 0;
    entry.directory = S_ISDIR(info.st_mode);
    entry.readable = S_ISREG(info.st_mode);
    entry.writable = false;
    return entry;
}
}  // namespace

core::Result<std::string> PosixStorageOpaqueTokenProvider::GenerateToken() {
    std::array<unsigned char, 16> bytes{};
    std::size_t offset = 0;
    while (offset < bytes.size()) {
        const auto count = getrandom(bytes.data() + offset, bytes.size() - offset, 0);
        if (count < 0 && errno == EINTR) continue;
        if (count <= 0) {
            return core::Result<std::string>::Failure(
                Io("The operating-system CSPRNG could not provide an opaque storage token."));
        }
        offset += static_cast<std::size_t>(count);
    }
    static constexpr char kHex[] = "0123456789abcdef";
    std::string token;
    token.reserve(bytes.size() * 2);
    for (const auto byte : bytes) {
        token.push_back(kHex[(byte >> 4) & 0x0f]);
        token.push_back(kHex[byte & 0x0f]);
    }
    return core::Result<std::string>::Success(std::move(token));
}

PosixReadOnlyStorageProvider::PosixReadOnlyStorageProvider(
    std::string provider_id, IStorageDirectoryProvider& directories,
    IStorageOpaqueTokenProvider& tokens, PosixReadOnlyStorageLimits limits)
    : provider_id_(std::move(provider_id)), directories_(directories),
      tokens_(tokens), limits_(limits) {}

bool PosixReadOnlyStorageProvider::ValidLocation(
    const StorageLocation& location) const {
    return !provider_id_.empty() && provider_id_.size() <= 128 &&
           location.provider_id == provider_id_ &&
           !location.opaque_location_id.empty() &&
           location.opaque_location_id.size() <= 512;
}

bool PosixReadOnlyStorageProvider::ValidName(const std::string& name) {
    if (name.empty() || name.size() > 255 || name == "." || name == "..")
        return false;
    for (const unsigned char ch : name) {
        if (ch == '/' || ch == 0 || ch < 0x20 || ch == 0x7f) return false;
    }
    return true;
}

bool PosixReadOnlyStorageProvider::ValidToken(const std::string& token) {
    if (token.empty() || token.size() > 128) return false;
    for (const unsigned char ch : token) {
        if (!((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
              (ch >= '0' && ch <= '9') || ch == '_' || ch == '-'))
            return false;
    }
    return true;
}

core::Result<StorageDirectoryHandle> PosixReadOnlyStorageProvider::OpenDirectory(
    const StorageLocation& location) const {
    if (!ValidLocation(location)) {
        return core::Result<StorageDirectoryHandle>::Failure(Invalid("Storage location is invalid."));
    }
    core::Result<StorageDirectoryHandle> opened =
        core::Result<StorageDirectoryHandle>::Failure(
            {core::ErrorCode::kInternalError,
             "Storage directory provider failed unexpectedly.", {}, false, false});
    try {
        opened = directories_.OpenLocationDirectory(location);
    } catch (...) {
        return core::Result<StorageDirectoryHandle>::Failure(
            {core::ErrorCode::kInternalError,
             "Storage directory provider threw an exception.", {}, false, false});
    }
    if (!opened.ok()) return opened;
    auto handle = std::move(opened.value());
    ScopedFd descriptor(handle.fd);
    handle.fd = -1;
    struct stat info {};
    if (descriptor.get() < 0 || handle.mount_generation == 0 ||
        fstat(descriptor.get(), &info) != 0 || !S_ISDIR(info.st_mode)) {
        return core::Result<StorageDirectoryHandle>::Failure(
            Denied("Storage location did not resolve to a generation-bound opened directory."));
    }
    handle.fd = descriptor.release();
    return core::Result<StorageDirectoryHandle>::Success(std::move(handle));
}

core::Result<std::string> PosixReadOnlyStorageProvider::NewToken() const {
    core::Result<std::string> generated =
        core::Result<std::string>::Failure(
            {core::ErrorCode::kInternalError,
             "Opaque token generation failed unexpectedly.", {}, false, false});
    try {
        generated = tokens_.GenerateToken();
    } catch (...) {
        return core::Result<std::string>::Failure(
            {core::ErrorCode::kInternalError,
             "Opaque token provider threw an exception.", {}, false, false});
    }
    if (!generated.ok()) return generated;
    if (!ValidToken(generated.value())) {
        return core::Result<std::string>::Failure(
            Invalid("Opaque token provider returned a malformed token."));
    }
    return generated;
}

core::Result<StoragePage> PosixReadOnlyStorageProvider::List(
    const StorageLocation& location, const std::string& page_token) try {
    if (!ValidLocation(location) || page_token.size() > 128) {
        return core::Result<StoragePage>::Failure(Invalid("Storage location or page token is invalid."));
    }
    if (limits_.page_entries == 0 || limits_.page_entries > 1024 ||
        limits_.max_directory_entries == 0 || limits_.max_directory_entries > 65536 ||
        limits_.max_cached_references == 0 || limits_.max_cached_references > 65536) {
        return core::Result<StoragePage>::Failure(
            Invalid("Storage provider limits are outside the supported bounds."));
    }
    std::string after_name;
    std::uint64_t page_generation = 0;
    if (!page_token.empty()) {
        std::lock_guard<std::mutex> lock(mutex_);
        const auto found = page_references_.find(page_token);
        if (found == page_references_.end() ||
            found->second.location_id != location.opaque_location_id) {
            return core::Result<StoragePage>::Failure(
                Invalid("Page token is unknown or belongs to another storage location."));
        }
        after_name = found->second.after_name;
        page_generation = found->second.mount_generation;
    }

    auto opened = OpenDirectory(location);
    if (!opened.ok()) return core::Result<StoragePage>::Failure(opened.error());
    const auto handle = opened.value();
    const int root_fd = handle.fd;
    if (!page_token.empty() && page_generation != handle.mount_generation) {
        close(root_fd);
        return core::Result<StoragePage>::Failure(
            {core::ErrorCode::kPreconditionFailed,
             "Storage page token belongs to a previous mount generation.", {}, false, false});
    }
    const int scan_fd = fcntl(root_fd, F_DUPFD_CLOEXEC, 0);
    if (scan_fd < 0) {
        close(root_fd);
        return core::Result<StoragePage>::Failure(Io("Could not duplicate storage directory descriptor."));
    }
    DIR* directory = fdopendir(scan_fd);
    if (directory == nullptr) {
        close(scan_fd);
        close(root_fd);
        return core::Result<StoragePage>::Failure(Io("Could not enumerate storage directory."));
    }

    struct ListedEntry {
        std::string name;
        struct stat info {};
    };
    std::vector<ListedEntry> entries;
    int scan_error = 0;
    try {
        while (true) {
            errno = 0;
            const auto* item = readdir(directory);
            if (item == nullptr) {
                scan_error = errno;
                break;
            }
            const std::string name(item->d_name);
            if (name == "." || name == ".." || !ValidName(name)) continue;
            struct stat info {};
            if (fstatat(root_fd, name.c_str(), &info, AT_SYMLINK_NOFOLLOW) != 0 ||
                !IsSupportedNode(info)) continue;
            entries.push_back({name, info});
            if (entries.size() > limits_.max_directory_entries) {
                closedir(directory);
                close(root_fd);
                return core::Result<StoragePage>::Failure(
                    Busy("Storage directory exceeds the configured enumeration limit."));
            }
        }
    } catch (...) {
        // Directory names and vector entries allocate while scanning. Keep
        // both raw descriptors closed if an allocation or library operation
        // throws before the normal cleanup path is reached.
        closedir(directory);
        close(root_fd);
        return core::Result<StoragePage>::Failure(
            {core::ErrorCode::kInternalError,
             "Storage directory enumeration failed while retaining entry metadata.",
             {}, false, false});
    }
    closedir(directory);
    if (scan_error != 0 || close(root_fd) != 0) {
        return core::Result<StoragePage>::Failure(
            Io("Storage directory enumeration was incomplete."));
    }

    std::sort(entries.begin(), entries.end(),
        [](const ListedEntry& left, const ListedEntry& right) {
            return left.name < right.name;
        });
    auto begin = after_name.empty()
        ? entries.begin()
        : std::upper_bound(entries.begin(), entries.end(), after_name,
            [](const std::string& name, const ListedEntry& entry) {
                return name < entry.name;
            });
    const auto available = static_cast<std::size_t>(
        std::distance(begin, entries.end()));
    const auto count = std::min(available, limits_.page_entries);

    StoragePage page;
    page.entries.reserve(count);
    std::vector<std::pair<std::string, EntryReference>> new_entries;
    new_entries.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        const auto& entry = *(begin + static_cast<std::ptrdiff_t>(i));
        auto token = NewToken();
        if (!token.ok()) return core::Result<StoragePage>::Failure(token.error());
        page.entries.push_back(MakeEntry(token.value(), entry.name, entry.info));
        new_entries.push_back(
            {token.value(), {location.opaque_location_id, handle.mount_generation,
             static_cast<std::uint64_t>(entry.info.st_dev),
             static_cast<std::uint64_t>(entry.info.st_ino), entry.name}});
    }

    const bool has_more = available > count;
    std::string next_token;
    if (has_more && !page.entries.empty()) {
        auto generated = NewToken();
        if (!generated.ok()) return core::Result<StoragePage>::Failure(generated.error());
        next_token = generated.value();
    }

    try {
        std::lock_guard<std::mutex> lock(mutex_);
        // A continuation request may have spent time scanning while a
        // concurrent first-page refresh invalidated its token. Revalidate
        // the exact token under the publication lock so stale work cannot
        // repopulate references after that refresh.
        if (!page_token.empty()) {
            const auto current_page = page_references_.find(page_token);
            if (current_page == page_references_.end() ||
                current_page->second.location_id != location.opaque_location_id ||
                current_page->second.mount_generation != handle.mount_generation ||
                current_page->second.after_name != after_name) {
                return core::Result<StoragePage>::Failure(
                    {core::ErrorCode::kPreconditionFailed,
                     "Storage page token was invalidated while the page was being prepared.",
                     {}, false, false});
            }
        }
        // Build a complete replacement cache off to the side. The live maps
        // are swapped only after every allocation and collision check passes.
        auto candidate_entries = entry_references_;
        auto candidate_pages = page_references_;
        if (page_token.empty()) {
            for (auto it = candidate_entries.begin(); it != candidate_entries.end();) {
                if (it->second.location_id == location.opaque_location_id)
                    it = candidate_entries.erase(it);
                else
                    ++it;
            }
            for (auto it = candidate_pages.begin(); it != candidate_pages.end();) {
                if (it->second.location_id == location.opaque_location_id)
                    it = candidate_pages.erase(it);
                else
                    ++it;
            }
        }
        if (candidate_entries.size() + new_entries.size() > limits_.max_cached_references ||
            (!next_token.empty() && candidate_pages.size() >= limits_.max_cached_references)) {
            return core::Result<StoragePage>::Failure(
                Busy("Storage opaque-reference cache is full; refresh the provider session."));
        }
        std::map<std::string, bool> batch_tokens;
        for (const auto& item : new_entries) {
            if (candidate_entries.count(item.first) != 0 ||
                candidate_pages.count(item.first) != 0 ||
                !batch_tokens.emplace(item.first, true).second) {
                return core::Result<StoragePage>::Failure(
                    Busy("Opaque token collision detected; retry listing."));
            }
        }
        if (!next_token.empty() &&
            (candidate_entries.count(next_token) != 0 ||
             batch_tokens.count(next_token) != 0 ||
             candidate_pages.count(next_token) != 0)) {
            return core::Result<StoragePage>::Failure(
                Busy("Opaque page token collision detected; retry listing."));
        }
        for (const auto& item : new_entries) {
            const auto inserted = candidate_entries.emplace(item.first, item.second);
            if (!inserted.second) {
                return core::Result<StoragePage>::Failure(
                    Busy("Opaque token collision detected; retry listing."));
            }
        }
        if (!next_token.empty()) {
            const auto inserted = candidate_pages.emplace(next_token,
                PageReference{location.opaque_location_id, handle.mount_generation,
                              page.entries.back().display_name});
            if (!inserted.second) {
                return core::Result<StoragePage>::Failure(
                    Busy("Opaque page token collision detected; retry listing."));
            }
        }
        entry_references_.swap(candidate_entries);
        page_references_.swap(candidate_pages);
    } catch (...) {
        return core::Result<StoragePage>::Failure(
            {core::ErrorCode::kInternalError,
             "Storage page references could not be published atomically.",
             {}, false, false});
    }
    page.next_page_token = std::move(next_token);
    return core::Result<StoragePage>::Success(std::move(page));
} catch (...) {
    return core::Result<StoragePage>::Failure(
        {core::ErrorCode::kInternalError,
         "Storage listing failed while preparing directory metadata or pagination references.",
         {}, false, false});
}

core::Result<StorageEntry> PosixReadOnlyStorageProvider::Stat(
    const StorageLocation& location, const std::string& opaque_entry_id) try {
    if (!ValidLocation(location) || !ValidToken(opaque_entry_id)) {
        return core::Result<StorageEntry>::Failure(Invalid("Storage entry reference is invalid."));
    }
    EntryReference reference;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        const auto found = entry_references_.find(opaque_entry_id);
        if (found == entry_references_.end() ||
            found->second.location_id != location.opaque_location_id) {
            return core::Result<StorageEntry>::Failure(
                Missing("Storage entry reference is unknown for this location."));
        }
        reference = found->second;
    }
    if (!ValidName(reference.name)) {
        return core::Result<StorageEntry>::Failure(Invalid("Resolved storage entry name is invalid."));
    }
    auto opened = OpenDirectory(location);
    if (!opened.ok()) return core::Result<StorageEntry>::Failure(opened.error());
    auto handle = std::move(opened.value());
    ScopedFd directory_fd(handle.fd);
    handle.fd = -1;
    if (handle.mount_generation != reference.mount_generation) {
        return core::Result<StorageEntry>::Failure(
            {core::ErrorCode::kPreconditionFailed,
             "Storage entry reference belongs to a previous mount generation.", {}, false, false});
    }
    struct stat info {};
    const int result = fstatat(directory_fd.get(), reference.name.c_str(),
                               &info, AT_SYMLINK_NOFOLLOW);
    if (result != 0 || !IsSupportedNode(info) ||
        static_cast<std::uint64_t>(info.st_dev) != reference.device_id ||
        static_cast<std::uint64_t>(info.st_ino) != reference.inode_id) {
        return core::Result<StorageEntry>::Failure(
            Missing("Storage entry no longer exists or is not a supported file type."));
    }
    return core::Result<StorageEntry>::Success(
        MakeEntry(opaque_entry_id, reference.name, info));
} catch (...) {
    return core::Result<StorageEntry>::Failure(
        {core::ErrorCode::kInternalError,
         "Storage metadata lookup failed while preparing its result.",
         {}, false, false});
}

core::Result<StorageReadBuffer> PosixReadOnlyStorageProvider::Read(
    const StorageLocation& location, const std::string& opaque_entry_id,
    std::uint64_t offset, std::uint32_t length) try {
    if (!ValidLocation(location) || !ValidToken(opaque_entry_id) ||
        length == 0 || length > limits_.max_read_bytes ||
        length > 1024U * 1024U) {
        return core::Result<StorageReadBuffer>::Failure(
            Invalid("Storage read request is invalid or exceeds the configured bound."));
    }

    EntryReference reference;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        const auto found = entry_references_.find(opaque_entry_id);
        if (found == entry_references_.end() ||
            found->second.location_id != location.opaque_location_id) {
            return core::Result<StorageReadBuffer>::Failure(
                Missing("Storage entry reference is unknown for this location."));
        }
        reference = found->second;
    }
    if (!ValidName(reference.name) ||
        offset > static_cast<std::uint64_t>(std::numeric_limits<off_t>::max())) {
        return core::Result<StorageReadBuffer>::Failure(
            Invalid("Storage entry name or read offset is invalid."));
    }

    auto opened = OpenDirectory(location);
    if (!opened.ok()) return core::Result<StorageReadBuffer>::Failure(opened.error());
    auto handle = std::move(opened.value());
    ScopedFd directory_fd(handle.fd);
    handle.fd = -1;
    if (handle.mount_generation != reference.mount_generation) {
        return core::Result<StorageReadBuffer>::Failure(
            {core::ErrorCode::kPreconditionFailed,
             "Storage entry reference belongs to a previous mount generation.",
             {}, false, false});
    }

    const int file_fd = openat(directory_fd.get(), reference.name.c_str(),
        O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
    const int open_error = errno;
    if (file_fd < 0) {
        return core::Result<StorageReadBuffer>::Failure(
            open_error == ENOENT || open_error == ELOOP
                ? Missing("Storage file no longer exists or is not safely openable.")
                : Io("Could not open storage file for bounded reading."));
    }

    ScopedFd file_descriptor(file_fd);
    struct stat before {};
    if (fstat(file_descriptor.get(), &before) != 0 || !S_ISREG(before.st_mode) ||
        static_cast<std::uint64_t>(before.st_dev) != reference.device_id ||
        static_cast<std::uint64_t>(before.st_ino) != reference.inode_id ||
        before.st_size < 0 || offset > static_cast<std::uint64_t>(before.st_size)) {
        return core::Result<StorageReadBuffer>::Failure(
            Denied("Storage entry is not a regular file or the read offset is out of range."));
    }

    const auto available = static_cast<std::uint64_t>(before.st_size) - offset;
    const auto wanted = static_cast<std::size_t>(
        std::min<std::uint64_t>(available, length));
    StorageReadBuffer bytes(wanted);
    std::size_t completed = 0;
    while (completed < wanted) {
        const auto count = pread(file_descriptor.get(), bytes.data() + completed,
            wanted - completed, static_cast<off_t>(offset + completed));
        if (count < 0 && errno == EINTR) continue;
        if (count <= 0) {
            return core::Result<StorageReadBuffer>::Failure(
                Io("Storage file changed or ended during a bounded read."));
        }
        completed += static_cast<std::size_t>(count);
    }

    struct stat after {};
    const bool stable = fstat(file_descriptor.get(), &after) == 0 &&
        SameFileVersion(before, after);
    if (!stable) {
        return core::Result<StorageReadBuffer>::Failure(
            {core::ErrorCode::kPreconditionFailed,
             "Storage file changed while it was being read.", {}, false, false});
    }
    return core::Result<StorageReadBuffer>::Success(std::move(bytes));
} catch (...) {
    return core::Result<StorageReadBuffer>::Failure(
        {core::ErrorCode::kInternalError,
         "Storage read failed while preparing or validating its result.",
         {}, false, false});
}

core::Result<bool> PosixReadOnlyStorageProvider::Copy(
    const StorageLocation&, const std::string&, const StorageLocation&,
    const std::string&, const std::string&) {
    return core::Result<bool>::Failure(
        Denied("Copy is disabled by the read-only POSIX storage provider."));
}

core::Result<bool> PosixReadOnlyStorageProvider::Delete(
    const StorageLocation&, const std::string&, const std::string&) {
    return core::Result<bool>::Failure(
        Denied("Delete is disabled by the read-only POSIX storage provider."));
}

}  // namespace adamz::storage
