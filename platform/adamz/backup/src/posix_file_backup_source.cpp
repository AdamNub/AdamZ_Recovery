#include "adamz/backup/posix_file_backup_source.h"

#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <limits>
#include <new>
#include <utility>
#include <vector>

namespace adamz::backup {
namespace {
core::Error SourceError(core::ErrorCode code, const std::string& message) {
    return {code, message, "posix-file-backup-source", code == core::ErrorCode::kIoFailure, false};
}
bool Supported(const struct stat& st) {
    return S_ISREG(st.st_mode) || S_ISDIR(st.st_mode);
}
bool InternalRestoreOrArchiveArtifact(const std::string& name) {
    return name == ".adamz-restore.lock" ||
           name == ".adamz-restore-private" ||
           name.rfind(".adamz-restore-tmp-", 0) == 0 ||
           name.rfind(".adamz-file-tmp-", 0) == 0 ||
           name.rfind(".adamz-tmp-", 0) == 0;
}
std::int64_t MtimeNs(const struct stat& st) {
    return static_cast<std::int64_t>(st.st_mtim.tv_sec) * 1000000000LL +
           static_cast<std::int64_t>(st.st_mtim.tv_nsec);
}
bool SameVersion(const struct stat& a, const struct stat& b) {
    return a.st_dev == b.st_dev && a.st_ino == b.st_ino &&
        a.st_size == b.st_size && a.st_mtim.tv_sec == b.st_mtim.tv_sec &&
        a.st_mtim.tv_nsec == b.st_mtim.tv_nsec &&
        a.st_ctim.tv_sec == b.st_ctim.tv_sec &&
        a.st_ctim.tv_nsec == b.st_ctim.tv_nsec;
}
}  // namespace

PosixFileBackupSource::PosixFileBackupSource(
    storage::StorageLocation location, storage::IStorageDirectoryProvider& directories,
    storage::IStorageOpaqueTokenProvider& tokens, PosixFileBackupSourceLimits limits)
    : location_(std::move(location)), directories_(directories), tokens_(tokens),
      limits_(limits) {}

bool PosixFileBackupSource::ValidComponent(const std::string& value) {
    if (value.empty() || value == "." || value == ".." || value.size() > 255) return false;
    for (const unsigned char c : value) {
        if (c == '/' || c == '\\' || c == 0 || c < 0x20 || c == 0x7f) return false;
    }
    return true;
}
bool PosixFileBackupSource::ValidToken(const std::string& value) {
    if (value.empty() || value.size() > 128) return false;
    for (const unsigned char c : value) {
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '-' || c == '_')) return false;
    }
    return true;
}
core::Result<std::string> PosixFileBackupSource::NewToken() const {
    try {
        auto token = tokens_.GenerateToken();
        if (!token.ok()) return token;
        if (!ValidToken(token.value())) return core::Result<std::string>::Failure(
            SourceError(core::ErrorCode::kInvalidArgument, "Opaque token provider returned an invalid token."));
        return token;
    } catch (const std::bad_alloc&) {
        return core::Result<std::string>::Failure(
            SourceError(core::ErrorCode::kIoFailure, "Unable to allocate an opaque file token."));
    } catch (...) {
        return core::Result<std::string>::Failure(
            SourceError(core::ErrorCode::kInternalError, "Opaque token provider raised an unexpected exception."));
    }
}
core::Result<storage::StorageDirectoryHandle> PosixFileBackupSource::OpenRoot() const {
    if (location_.provider_id.empty() || location_.opaque_location_id.empty())
        return core::Result<storage::StorageDirectoryHandle>::Failure(
            SourceError(core::ErrorCode::kInvalidArgument, "Storage location is invalid."));
    core::Result<storage::StorageDirectoryHandle> root =
        core::Result<storage::StorageDirectoryHandle>::Failure(
            SourceError(core::ErrorCode::kInternalError, "Storage directory provider failed."));
    try {
        root = directories_.OpenLocationDirectory(location_);
    } catch (const std::bad_alloc&) {
        return core::Result<storage::StorageDirectoryHandle>::Failure(
            SourceError(core::ErrorCode::kIoFailure, "Unable to allocate storage directory result."));
    } catch (...) {
        return core::Result<storage::StorageDirectoryHandle>::Failure(
            SourceError(core::ErrorCode::kInternalError, "Storage directory provider raised an exception."));
    }
    if (!root.ok()) return root;
    struct stat st {};
    if (root.value().fd < 0 || root.value().mount_generation == 0 ||
        fstat(root.value().fd, &st) != 0 || !S_ISDIR(st.st_mode)) {
        if (root.value().fd >= 0) close(root.value().fd);
        return core::Result<storage::StorageDirectoryHandle>::Failure(
            SourceError(core::ErrorCode::kPolicyDenied, "Storage root is not a valid generation-bound directory."));
    }
    return root;
}
core::Result<int> PosixFileBackupSource::OpenRelative(
    const storage::StorageDirectoryHandle& root, const std::string& relative_path,
    bool directory) const {
    int current = dup(root.fd);
    if (current < 0) return core::Result<int>::Failure(
        SourceError(core::ErrorCode::kIoFailure, "Could not duplicate storage root descriptor."));
    if (relative_path.empty()) {
        if (!directory) { close(current); return core::Result<int>::Failure(
            SourceError(core::ErrorCode::kInvalidArgument, "A file reference cannot name the storage root.")); }
        return core::Result<int>::Success(current);
    }
    try {
        std::size_t start = 0;
        while (start < relative_path.size()) {
            const auto end = relative_path.find('/', start);
            const std::string component = relative_path.substr(start,
                end == std::string::npos ? std::string::npos : end - start);
            if (!ValidComponent(component)) { close(current); return core::Result<int>::Failure(
                SourceError(core::ErrorCode::kInvalidArgument, "Stored relative path is malformed.")); }
            const bool last = end == std::string::npos;
            const int flags = O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK |
                ((!last || directory) ? O_DIRECTORY : 0);
            const int next = openat(current, component.c_str(), flags);
            const int saved_errno = errno;
            close(current);
            if (next < 0) return core::Result<int>::Failure(SourceError(
                saved_errno == ENOENT ? core::ErrorCode::kTargetNotFound : core::ErrorCode::kIoFailure,
                "Could not safely open a referenced storage entry."));
            current = next;
            if (last) break;
            start = end + 1;
        }
        return core::Result<int>::Success(current);
    } catch (const std::bad_alloc&) {
        close(current);
        return core::Result<int>::Failure(
            SourceError(core::ErrorCode::kIoFailure, "Unable to allocate a storage path component."));
    } catch (...) {
        close(current);
        return core::Result<int>::Failure(
            SourceError(core::ErrorCode::kInternalError, "Unexpected failure while opening a storage path."));
    }
}

core::Result<std::vector<FileBackupEntry>> PosixFileBackupSource::ListRoot(
    const std::string& page_token, std::string* next_page_token) {
    auto root = OpenRoot();
    if (!root.ok()) return core::Result<std::vector<FileBackupEntry>>::Failure(root.error());
    return ListDirectory({}, {}, root.value().mount_generation, root.value().fd,
                         page_token, next_page_token);
}
core::Result<std::vector<FileBackupEntry>> PosixFileBackupSource::ListChildren(
    const std::string& directory_entry_id, const std::string& page_token,
    std::string* next_page_token) {
    EntryReference reference;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        const auto it = entries_.find(directory_entry_id);
        if (it == entries_.end() || it->second.type != FileBackupEntryType::kDirectory)
            return core::Result<std::vector<FileBackupEntry>>::Failure(
                SourceError(core::ErrorCode::kTargetNotFound, "Directory reference is unknown."));
        reference = it->second;
    }
    auto root = OpenRoot();
    if (!root.ok()) return core::Result<std::vector<FileBackupEntry>>::Failure(root.error());
    if (root.value().mount_generation != reference.generation) {
        close(root.value().fd);
        return core::Result<std::vector<FileBackupEntry>>::Failure(
            SourceError(core::ErrorCode::kPreconditionFailed, "Directory belongs to a stale mount generation."));
    }
    auto opened = OpenRelative(root.value(), reference.relative_path, true);
    close(root.value().fd);
    if (!opened.ok()) return core::Result<std::vector<FileBackupEntry>>::Failure(opened.error());
    struct stat st {};
    if (fstat(opened.value(), &st) != 0 ||
        static_cast<std::uint64_t>(st.st_dev) != reference.device ||
        static_cast<std::uint64_t>(st.st_ino) != reference.inode) {
        close(opened.value());
        return core::Result<std::vector<FileBackupEntry>>::Failure(
            SourceError(core::ErrorCode::kPreconditionFailed, "Directory identity changed."));
    }
    return ListDirectory(directory_entry_id, reference.relative_path,
        reference.generation, opened.value(), page_token, next_page_token);
}

core::Result<std::vector<FileBackupEntry>> PosixFileBackupSource::ListDirectory(
    const std::string& directory_id, const std::string& relative_path,
    std::uint64_t generation, int directory_fd, const std::string& page_token,
    std::string* next_page_token) {
    if (!next_page_token || limits_.page_entries == 0 || limits_.page_entries > 1024 ||
        limits_.max_directory_entries == 0 || limits_.max_directory_entries > 65536 ||
        limits_.max_cached_references == 0 || limits_.max_cached_references > 65536) {
        close(directory_fd);
        return core::Result<std::vector<FileBackupEntry>>::Failure(
            SourceError(core::ErrorCode::kInvalidArgument, "Directory listing limits or output are invalid."));
    }
    std::string after;
    if (!page_token.empty()) {
        std::lock_guard<std::mutex> lock(mutex_);
        const auto it = pages_.find(page_token);
        if (it == pages_.end() || it->second.directory_id != directory_id ||
            it->second.generation != generation) {
            close(directory_fd);
            return core::Result<std::vector<FileBackupEntry>>::Failure(
                SourceError(core::ErrorCode::kPreconditionFailed, "Directory page token is stale or belongs elsewhere."));
        }
        try {
            after = it->second.after_name;
        } catch (const std::bad_alloc&) {
            close(directory_fd);
            return core::Result<std::vector<FileBackupEntry>>::Failure(
                SourceError(core::ErrorCode::kIoFailure, "Unable to copy directory pagination state."));
        } catch (...) {
            close(directory_fd);
            return core::Result<std::vector<FileBackupEntry>>::Failure(
                SourceError(core::ErrorCode::kInternalError, "Unexpected failure copying directory pagination state."));
        }
    }
    struct stat directory_before {};
    if (fstat(directory_fd, &directory_before) != 0 || !S_ISDIR(directory_before.st_mode)) {
        close(directory_fd);
        return core::Result<std::vector<FileBackupEntry>>::Failure(
            SourceError(core::ErrorCode::kIoFailure, "Could not validate directory before enumeration."));
    }
    const int scan_fd = dup(directory_fd);
    if (scan_fd < 0) { close(directory_fd); return core::Result<std::vector<FileBackupEntry>>::Failure(
        SourceError(core::ErrorCode::kIoFailure, "Could not duplicate directory descriptor.")); }
    DIR* dir = fdopendir(scan_fd);
    if (!dir) { close(scan_fd); close(directory_fd); return core::Result<std::vector<FileBackupEntry>>::Failure(
        SourceError(core::ErrorCode::kIoFailure, "Could not enumerate directory.")); }
    struct Item { std::string name; struct stat info; };
    std::vector<Item> items;
    int scan_error = 0;
    try {
        while (true) {
            errno = 0;
            const auto* de = readdir(dir);
            if (!de) { scan_error = errno; break; }
            std::string name(de->d_name);
            if (name == "." || name == ".." || !ValidComponent(name) ||
                InternalRestoreOrArchiveArtifact(name)) continue;
            struct stat st {};
            if (fstatat(directory_fd, name.c_str(), &st, AT_SYMLINK_NOFOLLOW) != 0) {
                closedir(dir); close(directory_fd);
                return core::Result<std::vector<FileBackupEntry>>::Failure(
                    SourceError(core::ErrorCode::kPreconditionFailed, "Directory entry changed during enumeration."));
            }
            if (!Supported(st)) continue;
            items.push_back({std::move(name), st});
            if (items.size() > limits_.max_directory_entries) {
                closedir(dir); close(directory_fd);
                return core::Result<std::vector<FileBackupEntry>>::Failure(
                    SourceError(core::ErrorCode::kResourceBusy, "Directory exceeds enumeration limit."));
            }
        }
    
    } catch (const std::bad_alloc&) {
        closedir(dir);
        close(directory_fd);
        return core::Result<std::vector<FileBackupEntry>>::Failure(
            SourceError(core::ErrorCode::kIoFailure, "Unable to allocate directory enumeration state."));
    }
    struct stat directory_after {};
    const bool directory_stable = fstat(directory_fd, &directory_after) == 0 &&
        SameVersion(directory_before, directory_after);
    closedir(dir);
    const int directory_close_result = close(directory_fd);
    if (scan_error != 0 || !directory_stable || directory_close_result != 0)
        return core::Result<std::vector<FileBackupEntry>>::Failure(
            SourceError(core::ErrorCode::kIoFailure, "Directory enumeration was incomplete."));
    std::sort(items.begin(), items.end(), [](const Item& a, const Item& b) { return a.name < b.name; });
    auto begin = after.empty() ? items.begin() : std::upper_bound(items.begin(), items.end(), after,
        [](const std::string& name, const Item& item) { return name < item.name; });
    const auto count = std::min<std::size_t>(limits_.page_entries,
        static_cast<std::size_t>(std::distance(begin, items.end())));
    std::vector<FileBackupEntry> result;
    std::vector<std::pair<std::string, EntryReference>> additions;
    std::string new_page;
    try {
        for (std::size_t i = 0; i < count; ++i) {
            const auto& item = *(begin + static_cast<std::ptrdiff_t>(i));
            auto token = NewToken();
            if (!token.ok()) return core::Result<std::vector<FileBackupEntry>>::Failure(token.error());
            const auto child_path = relative_path.empty() ? item.name : relative_path + "/" + item.name;
            const auto type = S_ISDIR(item.info.st_mode) ? FileBackupEntryType::kDirectory :
                FileBackupEntryType::kRegularFile;
            result.push_back({token.value(), item.name, type,
                type == FileBackupEntryType::kDirectory ? 0U :
                static_cast<std::uint64_t>(std::max<off_t>(0, item.info.st_size)),
                static_cast<std::uint32_t>(item.info.st_mode & 07777), MtimeNs(item.info),
                static_cast<std::int64_t>(item.info.st_ctim.tv_sec) * 1000000000LL +
                static_cast<std::int64_t>(item.info.st_ctim.tv_nsec)});
            additions.push_back({token.value(), {child_path, generation,
                static_cast<std::uint64_t>(item.info.st_dev), static_cast<std::uint64_t>(item.info.st_ino), type}});
        }
        *next_page_token = {};
        const bool more = std::distance(begin, items.end()) > static_cast<std::ptrdiff_t>(count);
        if (more && count != 0) {
            auto token = NewToken();
            if (!token.ok()) return core::Result<std::vector<FileBackupEntry>>::Failure(token.error());
            new_page = token.value();
        }
    } catch (const std::bad_alloc&) {
        return core::Result<std::vector<FileBackupEntry>>::Failure(
            SourceError(core::ErrorCode::kIoFailure, "Unable to allocate backup directory page."));
    }
    // Allocate all map nodes before mutating the live caches. std::map::merge
    // transfers the prepared nodes without allocating, so a bad_alloc cannot
    // leave a partially published page of opaque references.
    std::map<std::string, EntryReference> pending_entries;
    std::map<std::string, PageReference> pending_pages;
    try {
        for (const auto& item : additions) {
            if (!pending_entries.emplace(item.first, item.second).second) {
                return core::Result<std::vector<FileBackupEntry>>::Failure(
                    SourceError(core::ErrorCode::kResourceBusy,
                                "Opaque token collision detected within a page."));
            }
        }
        if (!new_page.empty()) {
            pending_pages.emplace(new_page,
                PageReference{directory_id, result.back().name, generation});
        }
    } catch (const std::bad_alloc&) {
        return core::Result<std::vector<FileBackupEntry>>::Failure(
            SourceError(core::ErrorCode::kIoFailure,
                        "Unable to prepare opaque file-reference cache entries."));
    }
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (entries_.size() + pages_.size() + pending_entries.size() +
                pending_pages.size() > limits_.max_cached_references)
            return core::Result<std::vector<FileBackupEntry>>::Failure(
                SourceError(core::ErrorCode::kResourceBusy, "Opaque reference and page-token cache is full."));
        for (const auto& item : pending_entries) {
            if (entries_.count(item.first) || pages_.count(item.first))
                return core::Result<std::vector<FileBackupEntry>>::Failure(
                    SourceError(core::ErrorCode::kResourceBusy, "Opaque token collision detected."));
        }
        for (const auto& item : pending_pages) {
            if (entries_.count(item.first) || pages_.count(item.first) ||
                pending_entries.count(item.first))
                return core::Result<std::vector<FileBackupEntry>>::Failure(
                    SourceError(core::ErrorCode::kResourceBusy, "Page token collision detected."));
        }
        entries_.merge(pending_entries);
        pages_.merge(pending_pages);
    }
    *next_page_token = std::move(new_page);
    return core::Result<std::vector<FileBackupEntry>>::Success(std::move(result));
}

core::Result<FileBackupEntry> PosixFileBackupSource::Stat(const std::string& id) {
    EntryReference ref;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        const auto it = entries_.find(id);
        if (it == entries_.end()) return core::Result<FileBackupEntry>::Failure(
            SourceError(core::ErrorCode::kTargetNotFound, "Opaque file reference is unknown."));
        ref = it->second;
    }
    auto root = OpenRoot();
    if (!root.ok()) return core::Result<FileBackupEntry>::Failure(root.error());
    if (root.value().mount_generation != ref.generation) { close(root.value().fd);
        return core::Result<FileBackupEntry>::Failure(SourceError(
            core::ErrorCode::kPreconditionFailed, "File reference belongs to a stale mount generation.")); }
    auto opened = OpenRelative(root.value(), ref.relative_path, ref.type == FileBackupEntryType::kDirectory);
    close(root.value().fd);
    if (!opened.ok()) return core::Result<FileBackupEntry>::Failure(opened.error());
    struct stat st {};
    const bool valid = fstat(opened.value(), &st) == 0 && Supported(st) &&
        static_cast<std::uint64_t>(st.st_dev) == ref.device &&
        static_cast<std::uint64_t>(st.st_ino) == ref.inode &&
        ((ref.type == FileBackupEntryType::kDirectory && S_ISDIR(st.st_mode)) ||
         (ref.type == FileBackupEntryType::kRegularFile && S_ISREG(st.st_mode)));
    close(opened.value());
    if (!valid) return core::Result<FileBackupEntry>::Failure(SourceError(
        core::ErrorCode::kPreconditionFailed, "File identity or type changed."));
    const auto slash = ref.relative_path.find_last_of('/');
    const auto name = ref.relative_path.substr(slash == std::string::npos ? 0 : slash + 1);
    return core::Result<FileBackupEntry>::Success({id, name, ref.type,
        ref.type == FileBackupEntryType::kDirectory ? 0U :
        static_cast<std::uint64_t>(std::max<off_t>(0, st.st_size)),
        static_cast<std::uint32_t>(st.st_mode & 07777), MtimeNs(st),
        static_cast<std::int64_t>(st.st_ctim.tv_sec) * 1000000000LL +
        static_cast<std::int64_t>(st.st_ctim.tv_nsec)});
}

void PosixFileBackupSource::InvalidateMountGeneration(std::uint64_t generation) {
    if (generation == 0) return;
    std::lock_guard<std::mutex> lock(mutex_);
    for (auto it = entries_.begin(); it != entries_.end();) {
        if (it->second.generation == generation) it = entries_.erase(it);
        else ++it;
    }
    for (auto it = pages_.begin(); it != pages_.end();) {
        if (it->second.generation == generation) it = pages_.erase(it);
        else ++it;
    }
}

void PosixFileBackupSource::InvalidateAllReferences() {
    std::lock_guard<std::mutex> lock(mutex_);
    entries_.clear();
    pages_.clear();
}

core::Result<std::vector<std::uint8_t>> PosixFileBackupSource::Read(
    const std::string& id, std::uint64_t offset, std::uint32_t length) {
    if (length == 0 || length > limits_.max_read_bytes || length > 1024U * 1024U ||
        offset > static_cast<std::uint64_t>(std::numeric_limits<off_t>::max()))
        return core::Result<std::vector<std::uint8_t>>::Failure(SourceError(
            core::ErrorCode::kInvalidArgument, "Read range is invalid or exceeds the configured bound."));
    EntryReference ref;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        const auto it = entries_.find(id);
        if (it == entries_.end() || it->second.type != FileBackupEntryType::kRegularFile)
            return core::Result<std::vector<std::uint8_t>>::Failure(SourceError(
                core::ErrorCode::kTargetNotFound, "Readable file reference is unknown."));
        ref = it->second;
    }
    auto root = OpenRoot();
    if (!root.ok()) return core::Result<std::vector<std::uint8_t>>::Failure(root.error());
    if (root.value().mount_generation != ref.generation) { close(root.value().fd);
        return core::Result<std::vector<std::uint8_t>>::Failure(SourceError(
            core::ErrorCode::kPreconditionFailed, "File reference belongs to a stale mount generation.")); }
    auto opened = OpenRelative(root.value(), ref.relative_path, false);
    close(root.value().fd);
    if (!opened.ok()) return core::Result<std::vector<std::uint8_t>>::Failure(opened.error());
    struct stat before {};
    if (fstat(opened.value(), &before) != 0 || !S_ISREG(before.st_mode) ||
        static_cast<std::uint64_t>(before.st_dev) != ref.device ||
        static_cast<std::uint64_t>(before.st_ino) != ref.inode ||
        before.st_size < 0 || offset > static_cast<std::uint64_t>(before.st_size)) {
        close(opened.value());
        return core::Result<std::vector<std::uint8_t>>::Failure(SourceError(
            core::ErrorCode::kPreconditionFailed, "File is no longer the selected regular file."));
    }
    const auto want = static_cast<std::size_t>(std::min<std::uint64_t>(
        length, static_cast<std::uint64_t>(before.st_size) - offset));
    std::vector<std::uint8_t> bytes;
    try {
        bytes.resize(want);
    } catch (const std::bad_alloc&) {
        close(opened.value());
        return core::Result<std::vector<std::uint8_t>>::Failure(SourceError(
            core::ErrorCode::kIoFailure, "Unable to allocate the bounded file-read buffer."));
    }
    std::size_t done = 0;
    while (done < want) {
        const auto n = pread(opened.value(), bytes.data() + done, want - done,
                             static_cast<off_t>(offset + done));
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) { close(opened.value()); return core::Result<std::vector<std::uint8_t>>::Failure(
            SourceError(core::ErrorCode::kIoFailure, "File ended during bounded read.")); }
        done += static_cast<std::size_t>(n);
    }
    struct stat after {};
    const bool stable = fstat(opened.value(), &after) == 0 && SameVersion(before, after);
    close(opened.value());
    if (!stable) return core::Result<std::vector<std::uint8_t>>::Failure(SourceError(
        core::ErrorCode::kPreconditionFailed, "File changed during read."));
    return core::Result<std::vector<std::uint8_t>>::Success(std::move(bytes));
}
}  // namespace adamz::backup
