#include "adamz/backup/posix_file_restore_service.h"

#include <dirent.h>
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cctype>
#include <cstring>
#include <limits>
#include <map>
#include <memory>
#include <set>
#include <utility>
#include <type_traits>
#include <cstddef>

namespace adamz::backup {
namespace {
struct ScopedDir {
    explicit ScopedDir(DIR* stream = nullptr) noexcept : directory_(stream) {}
    ~ScopedDir() { Close(); }
    ScopedDir(const ScopedDir&) = delete;
    ScopedDir& operator=(const ScopedDir&) = delete;
    DIR* get() const noexcept { return directory_; }
    void Close() noexcept { if (directory_ != nullptr) { closedir(directory_); directory_ = nullptr; } }
private:
    DIR* directory_{nullptr};
};

constexpr std::uint32_t kMaximumChunk = 1024U * 1024U;
constexpr std::size_t kMaximumManifestEntries = 100000;
constexpr std::size_t kMaximumManifestBytes = 32U * 1024U * 1024U;
constexpr const char* kStagePrefix = ".adamz-restore-tmp-";
constexpr const char* kPrivateStageDirectory = ".adamz-restore-private";

core::Error RestoreError(core::ErrorCode code, const std::string& message,
                         bool retryable = false, bool partial = false) {
    return {code, message, "posix-file-restore", retryable, partial};
}

struct Fd {
    int value{-1};
    explicit Fd(int fd = -1) : value(fd) {}
    ~Fd() { Close(); }
    Fd(const Fd&) = delete;
    Fd& operator=(const Fd&) = delete;
    Fd(Fd&& other) noexcept : value(other.value) { other.value = -1; }
    Fd& operator=(Fd&& other) noexcept {
        if (this != &other) { Close(); value = other.value; other.value = -1; }
        return *this;
    }
    void Close() { if (value >= 0) { close(value); value = -1; } }
};

bool SafeToken(const std::string& token) {
    if (token.empty() || token.size() > 64) return false;
    return std::all_of(token.begin(), token.end(), [](unsigned char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
               (c >= '0' && c <= '9') || c == '-' || c == '_';
    });
}

bool SafeComponent(const std::string& name) {
    if (name.empty() || name.size() > 255 || name == "." || name == ".." ||
        name.back() == '.' || name.back() == ' ' ||
        name == ".adamz-restore.lock" || name == kPrivateStageDirectory ||
        name == "manifest.bin" || name == "manifest.tmp" ||
        name.rfind(kStagePrefix, 0) == 0 ||
        name.rfind(".adamz-file-tmp-", 0) == 0 ||
        name.rfind(".adamz-tmp-", 0) == 0) return false;
    for (const unsigned char c : name) {
        // ASCII-only names avoid Unicode normalization and cross-filesystem
        // case-fold ambiguities until a reviewed normalization layer exists.
        if (c < 0x20 || c > 0x7e || c == '/' || c == '\\' ||
            c == ':' || c == '<' || c == '>' || c == '"' ||
            c == '|' || c == '?' || c == '*') return false;
    }
    std::string stem = name.substr(0, name.find('.'));
    std::transform(stem.begin(), stem.end(), stem.begin(),
                   [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
    if (stem == "CON" || stem == "PRN" || stem == "AUX" || stem == "NUL")
        return false;
    if (stem.size() == 4 && (stem.rfind("COM", 0) == 0 || stem.rfind("LPT", 0) == 0) &&
        stem[3] >= '1' && stem[3] <= '9') return false;
    return true;
}

bool SafeRelativePath(const std::string& path, std::size_t max_bytes,
                      std::size_t max_depth) {
    if (path.empty() || path.size() > max_bytes || path.front() == '/' ||
        path.back() == '/') return false;
    std::size_t start = 0;
    std::size_t depth = 0;
    while (start < path.size()) {
        const auto end = path.find('/', start);
        const auto component = path.substr(
            start, end == std::string::npos ? std::string::npos : end - start);
        if (!SafeComponent(component) || ++depth > max_depth) return false;
        if (end == std::string::npos) break;
        start = end + 1;
    }
    return true;
}

std::string FoldAscii(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return value;
}

std::string ParentPath(const std::string& path) {
    const auto slash = path.rfind('/');
    return slash == std::string::npos ? std::string() : path.substr(0, slash);
}

std::string LeafName(const std::string& path) {
    const auto slash = path.rfind('/');
    return slash == std::string::npos ? path : path.substr(slash + 1);
}

bool IsHexDigest(const std::string& digest) {
    return digest.size() == 64 && std::all_of(
        digest.begin(), digest.end(), [](unsigned char c) {
            return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
        });
}

void AppendU32(std::vector<std::uint8_t>& out, std::uint32_t value) {
    for (unsigned int i = 0; i < 4; ++i)
        out.push_back(static_cast<std::uint8_t>(value >> (8U * i)));
}
void AppendU64(std::vector<std::uint8_t>& out, std::uint64_t value) {
    for (unsigned int i = 0; i < 8; ++i)
        out.push_back(static_cast<std::uint8_t>(value >> (8U * i)));
}
void AppendString(std::vector<std::uint8_t>& out, const std::string& value) {
    AppendU32(out, static_cast<std::uint32_t>(value.size()));
    out.insert(out.end(), value.begin(), value.end());
}

core::Result<std::string> ManifestFingerprint(
    const FileBackupManifest& manifest, IBackupDigestProvider& digests) {
    if (manifest.format_version != 1 || manifest.entries.empty() ||
        manifest.entries.size() > kMaximumManifestEntries) {
        return core::Result<std::string>::Failure(
            RestoreError(core::ErrorCode::kResourceBusy, "Manifest fingerprint input exceeds bounds."));
    }
    std::size_t encoded_size = 24;
    for (const auto& entry : manifest.entries) {
        if (entry.relative_path.empty() || entry.relative_path.size() > 4096 ||
            entry.content_digest.size() > 64) {
            return core::Result<std::string>::Failure(
                RestoreError(core::ErrorCode::kInvalidArgument, "Manifest fingerprint entry is malformed."));
        }
        const std::size_t entry_size = 4 + entry.relative_path.size() + 1 + 8 + 4 + 8 + 8 +
                                       4 + entry.content_digest.size();
        if (entry_size > kMaximumManifestBytes - encoded_size) {
            return core::Result<std::string>::Failure(
                RestoreError(core::ErrorCode::kResourceBusy, "Manifest fingerprint input is too large."));
        }
        encoded_size += entry_size;
    }
    std::vector<std::uint8_t> canonical;
    canonical.insert(canonical.end(), {'A','D','A','M','Z','R','S','T'});
    AppendU32(canonical, manifest.format_version);
    AppendU64(canonical, manifest.total_bytes);
    AppendU32(canonical, static_cast<std::uint32_t>(manifest.entries.size()));
    for (const auto& entry : manifest.entries) {
        AppendString(canonical, entry.relative_path);
        canonical.push_back(entry.type == FileBackupEntryType::kDirectory ? 1 : 0);
        AppendU64(canonical, entry.size_bytes);
        AppendU32(canonical, entry.mode);
        AppendU64(canonical, static_cast<std::uint64_t>(entry.modified_time_ns));
        AppendU64(canonical, static_cast<std::uint64_t>(entry.change_time_ns));
        AppendString(canonical, entry.content_digest);
    }
    auto session = digests.CreateSha256();
    if (!session.ok()) return core::Result<std::string>::Failure(session.error());
    if (!session.value()) return core::Result<std::string>::Failure(
        RestoreError(core::ErrorCode::kInternalError, "Digest provider returned no session."));
    auto updated = session.value()->Update(canonical);
    if (!updated.ok()) return core::Result<std::string>::Failure(updated.error());
    if (!updated.value()) return core::Result<std::string>::Failure(
        RestoreError(core::ErrorCode::kIntegrityFailure, "Manifest fingerprint update failed."));
    return session.value()->Finish();
}

core::Result<std::map<std::string, FileBackupRecord>> ValidateManifest(
    const FileBackupManifest& manifest, const FileRestoreLimits& limits) {
    if (manifest.format_version != 1 || manifest.entries.empty() ||
        manifest.entries.size() > std::min(limits.max_entries, kMaximumManifestEntries) ||
        manifest.total_bytes > limits.max_total_bytes) {
        return core::Result<std::map<std::string, FileBackupRecord>>::Failure(
            RestoreError(core::ErrorCode::kResourceBusy, "Restore manifest exceeds supported bounds."));
    }

    std::map<std::string, FileBackupRecord> entries;
    std::set<std::string> folded;
    std::uint64_t total = 0;
    std::size_t encoded_size = 24;
    for (const auto& entry : manifest.entries) {
        const std::size_t entry_size = 4 + entry.relative_path.size() + 1 + 8 + 4 + 8 + 8 +
                                       4 + entry.content_digest.size();
        if (entry_size > kMaximumManifestBytes - encoded_size) {
            return core::Result<std::map<std::string, FileBackupRecord>>::Failure(
                RestoreError(core::ErrorCode::kResourceBusy, "Restore manifest exceeds encoded-size limit."));
        }
        encoded_size += entry_size;
        if (!SafeRelativePath(entry.relative_path, limits.max_path_bytes, limits.max_depth) ||
            !folded.insert(FoldAscii(entry.relative_path)).second) {
            return core::Result<std::map<std::string, FileBackupRecord>>::Failure(
                RestoreError(core::ErrorCode::kIntegrityFailure,
                             "Manifest contains an unsafe or case-colliding path."));
        }
        if (entry.type == FileBackupEntryType::kDirectory) {
            if (entry.size_bytes != 0 || !entry.content_digest.empty()) {
                return core::Result<std::map<std::string, FileBackupRecord>>::Failure(
                    RestoreError(core::ErrorCode::kIntegrityFailure,
                                 "Directory metadata contains file payload fields."));
            }
        } else if (entry.type == FileBackupEntryType::kRegularFile) {
            if (!IsHexDigest(entry.content_digest) ||
                entry.size_bytes > limits.max_total_bytes ||
                entry.size_bytes > static_cast<std::uint64_t>(std::numeric_limits<off_t>::max()) ||
                entry.size_bytes > std::numeric_limits<std::uint64_t>::max() - total) {
                return core::Result<std::map<std::string, FileBackupRecord>>::Failure(
                    RestoreError(core::ErrorCode::kIntegrityFailure,
                                 "File digest or size is invalid."));
            }
            total += entry.size_bytes;
        } else {
            return core::Result<std::map<std::string, FileBackupRecord>>::Failure(
                RestoreError(core::ErrorCode::kIntegrityFailure, "Unsupported manifest entry type."));
        }
        if (!entries.emplace(entry.relative_path, entry).second) {
            return core::Result<std::map<std::string, FileBackupRecord>>::Failure(
                RestoreError(core::ErrorCode::kIntegrityFailure, "Manifest contains duplicate paths."));
        }
    }
    if (total != manifest.total_bytes) {
        return core::Result<std::map<std::string, FileBackupRecord>>::Failure(
            RestoreError(core::ErrorCode::kIntegrityFailure, "Manifest total byte count is inconsistent."));
    }

    // Every parent must be an explicit directory. This rejects file/directory
    // prefix collisions and prevents implicit path interpretation.
    for (const auto& item : entries) {
        std::string parent = ParentPath(item.first);
        while (!parent.empty()) {
            const auto found = entries.find(parent);
            if (found == entries.end() || found->second.type != FileBackupEntryType::kDirectory) {
                return core::Result<std::map<std::string, FileBackupRecord>>::Failure(
                    RestoreError(core::ErrorCode::kIntegrityFailure,
                                 "Manifest parent path is missing or is not a directory."));
            }
            parent = ParentPath(parent);
        }
    }
    return core::Result<std::map<std::string, FileBackupRecord>>::Success(std::move(entries));
}

core::Result<std::vector<FileBackupRecord>> SelectEntries(
    const std::map<std::string, FileBackupRecord>& entries,
    const std::vector<std::string>& selected_paths, const FileRestoreLimits& limits) {
    if (selected_paths.empty() || selected_paths.size() > limits.max_entries) {
        return core::Result<std::vector<FileBackupRecord>>::Failure(
            RestoreError(core::ErrorCode::kInvalidArgument, "A bounded nonempty restore selection is required."));
    }
    std::set<std::string> selected;
    for (const auto& path : selected_paths) {
        const auto found = entries.find(path);
        if (!SafeRelativePath(path, limits.max_path_bytes, limits.max_depth) ||
            found == entries.end() || !selected.insert(path).second) {
            return core::Result<std::vector<FileBackupRecord>>::Failure(
                RestoreError(core::ErrorCode::kInvalidArgument, "Restore selection is invalid or duplicated."));
        }
    }
    for (const auto& path : selected) {
        std::string parent = ParentPath(path);
        while (!parent.empty()) {
            if (selected.count(parent) != 0) {
                const auto ancestor = entries.find(parent);
                if (ancestor != entries.end() &&
                    ancestor->second.type == FileBackupEntryType::kDirectory) {
                    return core::Result<std::vector<FileBackupRecord>>::Failure(
                        RestoreError(core::ErrorCode::kInvalidArgument,
                                     "Restore selection contains overlapping parent and child paths."));
                }
            }
            parent = ParentPath(parent);
        }
    }

    std::set<std::string> included;
    for (const auto& path : selected) {
        const auto& item = entries.at(path);
        included.insert(path);
        if (item.type == FileBackupEntryType::kDirectory) {
            const std::string prefix = path + "/";
            for (auto candidate = entries.lower_bound(prefix);
                 candidate != entries.end() && candidate->first.rfind(prefix, 0) == 0;
                 ++candidate) {
                included.insert(candidate->first);
            }
        }
        std::string parent = ParentPath(path);
        while (!parent.empty()) {
            included.insert(parent);
            parent = ParentPath(parent);
        }
    }

    std::vector<FileBackupRecord> result;
    result.reserve(included.size());
    std::uint64_t bytes = 0;
    for (const auto& path : included) {
        const auto& entry = entries.at(path);
        if (entry.type == FileBackupEntryType::kRegularFile) {
            if (entry.size_bytes > limits.max_total_bytes - bytes) {
                return core::Result<std::vector<FileBackupRecord>>::Failure(
                    RestoreError(core::ErrorCode::kResourceBusy,
                                 "Selected restore payload exceeds the configured byte limit."));
            }
            bytes += entry.size_bytes;
        }
        result.push_back(entry);
    }
    if (result.size() > limits.max_entries) {
        return core::Result<std::vector<FileBackupRecord>>::Failure(
            RestoreError(core::ErrorCode::kResourceBusy, "Selected restore contains too many entries."));
    }
    std::sort(result.begin(), result.end(), [](const auto& a, const auto& b) {
        if (a.type != b.type) return a.type == FileBackupEntryType::kDirectory;
        const auto da = static_cast<std::size_t>(std::count(a.relative_path.begin(), a.relative_path.end(), '/'));
        const auto db = static_cast<std::size_t>(std::count(b.relative_path.begin(), b.relative_path.end(), '/'));
        if (da != db) return da < db;
        return a.relative_path < b.relative_path;
    });
    return core::Result<std::vector<FileBackupRecord>>::Success(std::move(result));
}

bool WriteAll(int fd, const std::uint8_t* bytes, std::size_t length) {
    std::size_t offset = 0;
    while (offset < length) {
        const auto written = write(fd, bytes + offset, length - offset);
        if (written < 0 && errno == EINTR) continue;
        if (written <= 0) return false;
        offset += static_cast<std::size_t>(written);
    }
    return true;
}

bool RemoveTreeContents(int directory_fd, std::size_t depth = 0) {
    if (depth > 64) return false;
    // dup() shares the directory file offset with the caller. Use a
    // fresh open file description so repeated cleanup scans start at entry 0.
    const int copy = openat(directory_fd, ".",
                            O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
    if (copy < 0) return false;
    ScopedDir directory(fdopendir(copy));
    if (directory.get() == nullptr) { close(copy); return false; }
    bool ok = true;
    for (;;) {
        errno = 0;
        auto* item = readdir(directory.get());
        if (item == nullptr) {
            if (errno != 0) ok = false;
            break;
        }
        const std::string name(item->d_name);
        if (name == "." || name == "..") continue;
        struct stat before {};
        if (fstatat(directory_fd, name.c_str(), &before, AT_SYMLINK_NOFOLLOW) != 0) {
            ok = false;
            break;
        }
        if (S_ISDIR(before.st_mode)) {
            Fd child(openat(directory_fd, name.c_str(),
                            O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW));
            struct stat opened {};
            if (child.value < 0 || fstat(child.value, &opened) != 0 ||
                !S_ISDIR(opened.st_mode) || opened.st_dev != before.st_dev ||
                opened.st_ino != before.st_ino ||
                !RemoveTreeContents(child.value, depth + 1)) {
                ok = false;
                break;
            }
            struct stat current {};
            if (fstatat(directory_fd, name.c_str(), &current, AT_SYMLINK_NOFOLLOW) != 0 ||
                !S_ISDIR(current.st_mode) || current.st_dev != before.st_dev ||
                current.st_ino != before.st_ino ||
                unlinkat(directory_fd, name.c_str(), AT_REMOVEDIR) != 0) {
                ok = false;
                break;
            }
        } else if (S_ISREG(before.st_mode)) {
            Fd file(openat(directory_fd, name.c_str(),
                           O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK));
            struct stat opened {};
            struct stat current {};
            if (file.value < 0 || fstat(file.value, &opened) != 0 ||
                !S_ISREG(opened.st_mode) || opened.st_dev != before.st_dev ||
                opened.st_ino != before.st_ino ||
                fstatat(directory_fd, name.c_str(), &current, AT_SYMLINK_NOFOLLOW) != 0 ||
                !S_ISREG(current.st_mode) || current.st_dev != before.st_dev ||
                current.st_ino != before.st_ino ||
                unlinkat(directory_fd, name.c_str(), 0) != 0) {
                ok = false;
                break;
            }
        } else if (S_ISLNK(before.st_mode)) {
            struct stat current {};
            if (fstatat(directory_fd, name.c_str(), &current, AT_SYMLINK_NOFOLLOW) != 0 ||
                !S_ISLNK(current.st_mode) || current.st_dev != before.st_dev ||
                current.st_ino != before.st_ino ||
                unlinkat(directory_fd, name.c_str(), 0) != 0) {
                ok = false;
                break;
            }
        } else {
            // Never remove devices, FIFOs, sockets, or unknown entry types.
            ok = false;
            break;
        }
    }
    directory.Close();
    return ok;
}

bool RemoveStage(int root_fd, const std::string& stage_name,
                 const struct stat& expected_owner) {
    struct stat named_status {};
    if (fstatat(root_fd, stage_name.c_str(), &named_status, AT_SYMLINK_NOFOLLOW) != 0)
        return false;
    if (!S_ISDIR(named_status.st_mode) || named_status.st_uid != geteuid() ||
        (named_status.st_mode & 0777) != 0700 ||
        named_status.st_dev != expected_owner.st_dev ||
        named_status.st_ino != expected_owner.st_ino) return false;
    Fd stage(openat(root_fd, stage_name.c_str(),
                    O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW));
    if (stage.value < 0) return false;
    struct stat opened_status {};
    if (fstat(stage.value, &opened_status) != 0 ||
        opened_status.st_dev != named_status.st_dev ||
        opened_status.st_ino != named_status.st_ino ||
        opened_status.st_dev != expected_owner.st_dev ||
        opened_status.st_ino != expected_owner.st_ino ||
        opened_status.st_uid != geteuid() ||
        (opened_status.st_mode & 0777) != 0700) return false;
    if (!RemoveTreeContents(stage.value) || fsync(stage.value) != 0) return false;
    // Do not remove a directory that replaced the staging name while its
    // contents were being cleaned. Compare the directory entry with the
    // already-opened inode immediately before the final unlink.
    struct stat final_named_status {};
    if (fstatat(root_fd, stage_name.c_str(), &final_named_status,
                AT_SYMLINK_NOFOLLOW) != 0 ||
        !S_ISDIR(final_named_status.st_mode) ||
        final_named_status.st_dev != opened_status.st_dev ||
        final_named_status.st_ino != opened_status.st_ino ||
        final_named_status.st_uid != geteuid() ||
        (final_named_status.st_mode & 0777) != 0700) return false;
    stage.Close();
    return unlinkat(root_fd, stage_name.c_str(), AT_REMOVEDIR) == 0 && fsync(root_fd) == 0;
}

core::Result<int> OpenParent(int root_fd, const std::string& path) {
    if (path.empty()) {
        const int duplicate = fcntl(root_fd, F_DUPFD_CLOEXEC, 0);
        return duplicate < 0
            ? core::Result<int>::Failure(RestoreError(
                  core::ErrorCode::kIoFailure, "Unable to duplicate staging directory."))
            : core::Result<int>::Success(duplicate);
    }
    int current = fcntl(root_fd, F_DUPFD_CLOEXEC, 0);
    if (current < 0) return core::Result<int>::Failure(
        RestoreError(core::ErrorCode::kIoFailure, "Unable to duplicate staging directory."));
    std::size_t start = 0;
    while (true) {
        const auto end = path.find('/', start);
        const auto component = path.substr(
            start, end == std::string::npos ? std::string::npos : end - start);
        const int next = openat(current, component.c_str(),
                                O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
        close(current);
        if (next < 0) return core::Result<int>::Failure(
            RestoreError(core::ErrorCode::kIntegrityFailure,
                         "Staging path contains a missing or unsafe directory."));
        current = next;
        if (end == std::string::npos) return core::Result<int>::Success(current);
        start = end + 1;
    }
}

bool ConvertTimestamp(std::int64_t nanoseconds, timespec* output) {
    if (output == nullptr) return false;
    std::int64_t seconds = nanoseconds / 1000000000LL;
    std::int64_t remainder = nanoseconds % 1000000000LL;
    if (remainder < 0) { --seconds; remainder += 1000000000LL; }
    const auto converted = static_cast<time_t>(seconds);
    if (static_cast<std::int64_t>(converted) != seconds) return false;
    output->tv_sec = converted;
    output->tv_nsec = static_cast<long>(remainder);
    return true;
}

bool ApplyFileMetadata(int fd, const FileBackupRecord& entry,
                        uid_t target_uid, gid_t target_gid) {
    const mode_t mode = static_cast<mode_t>(entry.mode & 0777U);
    struct stat before {};
    if (fstat(fd, &before) != 0) return false;
    if ((before.st_uid != target_uid || before.st_gid != target_gid) &&
        fchown(fd, target_uid, target_gid) != 0) return false;
    timespec times[2]{};
    times[0].tv_nsec = UTIME_OMIT;
    if (!ConvertTimestamp(entry.modified_time_ns, &times[1]) ||
        fchmod(fd, mode) != 0 || futimens(fd, times) != 0) return false;
    struct stat after {};
    return fstat(fd, &after) == 0 && after.st_uid == target_uid &&
           after.st_gid == target_gid && (after.st_mode & 0777) == mode &&
           fsync(fd) == 0;
}

bool ApplyDirectoryMetadata(int root_fd, const FileBackupRecord& entry,
                            uid_t target_uid, gid_t target_gid) {
    auto parent = OpenParent(root_fd, ParentPath(entry.relative_path));
    if (!parent.ok()) return false;
    Fd parent_fd(parent.value());
    Fd directory(openat(parent_fd.value, LeafName(entry.relative_path).c_str(),
                        O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW));
    if (directory.value < 0) return false;
    const mode_t mode = static_cast<mode_t>(entry.mode & 0777U);
    struct stat before {};
    if (fstat(directory.value, &before) != 0) return false;
    if ((before.st_uid != target_uid || before.st_gid != target_gid) &&
        fchown(directory.value, target_uid, target_gid) != 0) return false;
    timespec times[2]{};
    times[0].tv_nsec = UTIME_OMIT;
    if (!ConvertTimestamp(entry.modified_time_ns, &times[1]) ||
        fchmod(directory.value, mode) != 0 || futimens(directory.value, times) != 0)
        return false;
    struct stat after {};
    return fstat(directory.value, &after) == 0 && after.st_uid == target_uid &&
           after.st_gid == target_gid && (after.st_mode & 0777) == mode &&
           fsync(directory.value) == 0;
}

int RenameNoReplace(int old_directory, const char* old_name,
                    int new_directory, const char* new_name) {
#if defined(SYS_renameat2)
    constexpr unsigned int kRenameNoReplace = 1U;
    return static_cast<int>(syscall(SYS_renameat2, old_directory, old_name,
                                    new_directory, new_name, kRenameNoReplace));
#elif defined(__NR_renameat2)
    constexpr unsigned int kRenameNoReplace = 1U;
    return static_cast<int>(syscall(__NR_renameat2, old_directory, old_name,
                                    new_directory, new_name, kRenameNoReplace));
#else
    (void)old_directory; (void)old_name; (void)new_directory; (void)new_name;
    errno = ENOSYS;
    return -1;
#endif
}


constexpr const char* kJournalPrefix = ".adamz-restore-journal-";
#pragma pack(push, 1)
struct RestoreJournalRecord {
    char magic[8];
    std::uint32_t version;
    std::uint64_t target_device;
    std::uint64_t target_inode;
    char filesystem_identity[257];
    std::uint64_t stage_device;
    std::uint64_t stage_inode;
    char stage_name[96];
    char final_name[256];
    std::uint32_t checksum;
};
#pragma pack(pop)
static_assert(std::is_trivially_copyable<RestoreJournalRecord>::value, "journal record must be byte-copyable");
static_assert(sizeof(RestoreJournalRecord) == 657, "restore journal v2 disk layout must remain stable");
std::uint32_t JournalChecksum(const RestoreJournalRecord& r) {
    const auto* p = reinterpret_cast<const unsigned char*>(&r);
    std::uint32_t h = 2166136261U;
    for (std::size_t i=0; i<offsetof(RestoreJournalRecord, checksum); ++i) { h ^= p[i]; h *= 16777619U; }
    return h;
}
bool ValidJournalRecord(const RestoreJournalRecord& r, const struct stat& target,
                        const std::string& filesystem_identity) {
    if (std::memcmp(r.magic,"ADMRSTJ1",8)!=0 || r.version!=2 ||
        r.target_device!=static_cast<std::uint64_t>(target.st_dev) ||
        r.target_inode!=static_cast<std::uint64_t>(target.st_ino) ||
        std::memchr(r.filesystem_identity, '\0', sizeof(r.filesystem_identity)) == nullptr ||
        filesystem_identity != r.filesystem_identity ||
        r.checksum!=JournalChecksum(r) ||
        std::memchr(r.stage_name,'\0',sizeof(r.stage_name))==nullptr ||
        std::memchr(r.final_name,'\0',sizeof(r.final_name))==nullptr) return false;
    const std::string stage(r.stage_name), final(r.final_name);
    if (r.stage_inode == 0 && r.stage_device != 0) return false;
    if (r.stage_inode != 0 &&
        r.stage_device != static_cast<std::uint64_t>(target.st_dev)) return false;
    return stage.rfind(kStagePrefix,0)==0 &&
        SafeToken(stage.substr(std::strlen(kStagePrefix))) && SafeComponent(final);
}
bool ReadJournalRecord(int fd, RestoreJournalRecord* record, off_t offset) {
    if (fd < 0 || record == nullptr || offset < 0) return false;
    auto* bytes = reinterpret_cast<std::uint8_t*>(record);
    std::size_t done = 0;
    while (done < sizeof(*record)) {
        const ssize_t count = pread(fd, bytes + done, sizeof(*record) - done,
                                    offset + static_cast<off_t>(done));
        if (count < 0 && errno == EINTR) continue;
        if (count <= 0) return false;
        done += static_cast<std::size_t>(count);
    }
    return true;
}
bool WriteJournalRecord(int fd, RestoreJournalRecord* r, off_t offset) {
    r->checksum=JournalChecksum(*r);
    const auto* p=reinterpret_cast<const std::uint8_t*>(r);
    std::size_t n=0;
    while (n < sizeof(*r)) {
        const auto k = pwrite(fd, p + n, sizeof(*r) - n,
                              offset + static_cast<off_t>(n));
        if (k < 0 && errno == EINTR) continue;
        if (k <= 0) return false;
        n += static_cast<std::size_t>(k);
    }
    return fsync(fd)==0;
}
bool RemoveJournal(int root,const std::string& name,const struct stat& expected) {
    struct stat now{};
    return fstatat(root,name.c_str(),&now,AT_SYMLINK_NOFOLLOW)==0 &&
        S_ISREG(now.st_mode)&&now.st_uid==geteuid()&&(now.st_mode&0777)==0600&&
        now.st_nlink==1&&now.st_dev==expected.st_dev&&now.st_ino==expected.st_ino&&
        unlinkat(root,name.c_str(),0)==0&&fsync(root)==0;
}
bool RemoveEmptyUnidentifiedStage(int root,const std::string& name) {
    Fd fd(openat(root,name.c_str(),O_RDONLY|O_DIRECTORY|O_CLOEXEC|O_NOFOLLOW));
    struct stat st{};
    if(fd.value<0||fstat(fd.value,&st)!=0||!S_ISDIR(st.st_mode)||
       st.st_uid!=geteuid()||(st.st_mode&0777)!=0700) return false;
    const int copy=openat(fd.value,".",O_RDONLY|O_DIRECTORY|O_CLOEXEC|O_NOFOLLOW);
    if(copy<0) return false;
    ScopedDir dir(fdopendir(copy)); if(!dir.get()){close(copy);return false;}
    for(;;){errno=0;auto* e=readdir(dir.get());if(!e){if(errno) return false;break;}
        const std::string n(e->d_name);if(n!="."&&n!="..") return false;}
    struct stat named{};
    if(fstatat(root,name.c_str(),&named,AT_SYMLINK_NOFOLLOW)!=0||
       named.st_dev!=st.st_dev||named.st_ino!=st.st_ino||!S_ISDIR(named.st_mode)) return false;
    fd.Close(); return unlinkat(root,name.c_str(),AT_REMOVEDIR)==0&&fsync(root)==0;
}

bool FinalizePublishedRestore(int target_fd, const std::string& final_name,
                             const RestoreJournalRecord& record,
                             const struct stat& target_status) {
    Fd published(openat(target_fd, final_name.c_str(),
                        O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW));
    struct stat before{};
    if (published.value < 0 || fstat(published.value, &before) != 0 ||
        !S_ISDIR(before.st_mode) ||
        before.st_dev != static_cast<dev_t>(record.stage_device) ||
        before.st_ino != static_cast<ino_t>(record.stage_inode)) return false;
    if ((before.st_uid != target_status.st_uid || before.st_gid != target_status.st_gid) &&
        fchown(published.value, target_status.st_uid, target_status.st_gid) != 0) return false;
    if (fchmod(published.value, 0700) != 0 || fsync(published.value) != 0) return false;
    struct stat after{}, named{};
    return fstat(published.value, &after) == 0 &&
        after.st_dev == before.st_dev && after.st_ino == before.st_ino &&
        after.st_uid == target_status.st_uid && after.st_gid == target_status.st_gid &&
        (after.st_mode & 0777) == 0700 &&
        fstatat(target_fd, final_name.c_str(), &named, AT_SYMLINK_NOFOLLOW) == 0 &&
        S_ISDIR(named.st_mode) && named.st_dev == after.st_dev &&
        named.st_ino == after.st_ino && fsync(target_fd) == 0;
}

bool RecoverStaleStages(int root_fd, int target_fd, const std::string& filesystem_identity) {
    struct stat target{}; if(fstat(target_fd,&target)!=0||!S_ISDIR(target.st_mode)) return false;
    const int copy=openat(root_fd,".",O_RDONLY|O_DIRECTORY|O_CLOEXEC|O_NOFOLLOW);
    if(copy<0) return false;
    ScopedDir dir(fdopendir(copy)); if(!dir.get()){close(copy);return false;}
    std::vector<std::string> journals, stages;
    for (;;) {
        errno = 0;
        auto* e = readdir(dir.get());
        if (!e) { if (errno) return false; break; }
        std::string n(e->d_name);
        if (n == "." || n == "..") continue;
        if (journals.size() + stages.size() >= 1024) return false;
        if(n.rfind(kJournalPrefix,0)==0) journals.push_back(n);
        else if(n.rfind(kStagePrefix,0)==0) stages.push_back(n);
        else return false;
    }
    for(const auto& name:journals){
        Fd fd(openat(root_fd,name.c_str(),O_RDONLY|O_CLOEXEC|O_NOFOLLOW|O_NONBLOCK));
        struct stat js{}; if(fd.value<0||fstat(fd.value,&js)!=0||!S_ISREG(js.st_mode)||
            js.st_uid!=geteuid()||(js.st_mode&0777)!=0600||js.st_nlink!=1||
            (js.st_size<static_cast<off_t>(sizeof(RestoreJournalRecord))||
             js.st_size>static_cast<off_t>(2*sizeof(RestoreJournalRecord)))) return false;
        RestoreJournalRecord r[2]{};
        if(!ReadJournalRecord(fd.value,&r[0],0)||
           !ValidJournalRecord(r[0],target,filesystem_identity)) return false;
        RestoreJournalRecord selected=r[0];
        if(js.st_size==static_cast<off_t>(2*sizeof(RestoreJournalRecord))){
            if(!ReadJournalRecord(fd.value,&r[1],sizeof(RestoreJournalRecord))||
               !ValidJournalRecord(r[1],target,filesystem_identity)) return false;
            selected=r[1];
        }
        const std::string stage(selected.stage_name), final(selected.final_name);
        const std::string journal_token = name.substr(std::strlen(kJournalPrefix));
        const std::string stage_token = stage.substr(std::strlen(kStagePrefix));
        if (journal_token != stage_token) return false;
        struct stat ss{},fs{};
        bool se=fstatat(root_fd,stage.c_str(),&ss,AT_SYMLINK_NOFOLLOW)==0;
        if(!se&&errno!=ENOENT)return false;
        bool fe=fstatat(target_fd,final.c_str(),&fs,AT_SYMLINK_NOFOLLOW)==0;
        if(!fe&&errno!=ENOENT)return false;
        if(se){
            if(fe||!S_ISDIR(ss.st_mode)||ss.st_uid!=geteuid()||
               (ss.st_mode&0777)!=0700||ss.st_dev!=target.st_dev) return false;
            if(selected.stage_inode==0){if(!RemoveEmptyUnidentifiedStage(root_fd,stage))return false;}
            else {if(ss.st_dev!=static_cast<dev_t>(selected.stage_device)||
                     ss.st_ino!=static_cast<ino_t>(selected.stage_inode)||
                     !RemoveStage(root_fd,stage,ss)) return false;}
        } else if(fe){
            if(selected.stage_inode==0||!S_ISDIR(fs.st_mode)||
               fs.st_dev!=static_cast<dev_t>(selected.stage_device)||
               fs.st_ino!=static_cast<ino_t>(selected.stage_inode) ||
               !FinalizePublishedRestore(target_fd, final, selected, target)) return false;
        }
        if(!RemoveJournal(root_fd,name,js)) return false;
        // adamz-audit-allow: SA-FS-001 reason=C++ STL std::remove erase-remove idiom, not POSIX remove()
        stages.erase(std::remove(stages.begin(),stages.end(),stage),stages.end());
    }
    return stages.empty();
}


}  // namespace

core::Result<std::string> ComputeFileRestoreManifestFingerprint(
    const FileBackupManifest& manifest, IBackupDigestProvider& digests) {
    return ManifestFingerprint(manifest, digests);
}

core::Result<FileRestoreStagingHandle>
PosixFileRestoreStagingProvider::OpenPrivateStagingDirectory(
    const storage::StorageLocation& target_location,
    int target_directory_fd, std::uint64_t target_mount_generation) {
    (void)target_location;  // The already-open descriptor is the authority.
    if (target_directory_fd < 0 || target_mount_generation == 0) {
        return core::Result<FileRestoreStagingHandle>::Failure(
            RestoreError(core::ErrorCode::kInvalidArgument,
                         "A live target directory descriptor and mount generation are required."));
    }
    struct stat target_status {};
    if (fstat(target_directory_fd, &target_status) != 0 ||
        !S_ISDIR(target_status.st_mode) ||
        (target_status.st_mode & (S_IWGRP | S_IWOTH)) != 0) {
        return core::Result<FileRestoreStagingHandle>::Failure(
            RestoreError(core::ErrorCode::kPreconditionFailed,
                         "Target root is not suitable for a private restore namespace."));
    }
    bool created = false;
    if (mkdirat(target_directory_fd, kPrivateStageDirectory, 0700) == 0) {
        created = true;
    } else if (errno != EEXIST) {
        return core::Result<FileRestoreStagingHandle>::Failure(
            RestoreError(errno == EROFS ? core::ErrorCode::kUnsupportedCapability
                                        : core::ErrorCode::kIoFailure,
                         "Unable to create the private restore namespace.", true));
    }
    Fd staging(openat(target_directory_fd, kPrivateStageDirectory,
                      O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW));
    struct stat opened {}, named {};
    if (staging.value < 0 || fstat(staging.value, &opened) != 0 ||
        fstatat(target_directory_fd, kPrivateStageDirectory, &named,
                AT_SYMLINK_NOFOLLOW) != 0 ||
        !S_ISDIR(opened.st_mode) || !S_ISDIR(named.st_mode) ||
        opened.st_dev != target_status.st_dev || opened.st_ino == target_status.st_ino ||
        opened.st_dev != named.st_dev || opened.st_ino != named.st_ino ||
        opened.st_uid != geteuid() || (opened.st_mode & 0777) != 0700) {
        return core::Result<FileRestoreStagingHandle>::Failure(
            RestoreError(core::ErrorCode::kUnsupportedCapability,
                         "Existing private restore namespace failed ownership, mode, or filesystem checks."));
    }
    if ((created && fsync(target_directory_fd) != 0) || fsync(staging.value) != 0) {
        return core::Result<FileRestoreStagingHandle>::Failure(
            RestoreError(core::ErrorCode::kUnsupportedCapability,
                         "Target filesystem cannot durably open the private restore namespace."));
    }
    const int fd = staging.value;
    staging.value = -1;
    return core::Result<FileRestoreStagingHandle>::Success(
        {fd, target_mount_generation, std::make_shared<int>(target_mount_generation), true});
}

PosixFileRestoreService::PosixFileRestoreService(
    storage::IStorageDirectoryProvider& directories,
    IFileRestoreStagingProvider& staging,
    storage::IStorageOpaqueTokenProvider& tokens,
    IFileBackupArchiveReader& archive,
    IBackupDigestProvider& digests,
    IFileRestoreApprovalGate& approvals,
    const IFileRestoreEnablementPolicy& enablement,
    FileRestoreLimits limits, IFileRestoreFaultInjector* fault_injector)
    : directories_(directories), staging_(staging), tokens_(tokens), archive_(archive),
      digests_(digests), approvals_(approvals), enablement_(enablement),
      limits_(limits), fault_injector_(fault_injector) {}

core::Result<bool> PosixFileRestoreService::RecoverPendingTransactions(
    const std::string& backup_reference,
    const storage::StorageLocation& target_location,
    const std::string& target_reference,
    std::uint64_t expected_mount_generation) {
    try {
        if (backup_reference.empty() || backup_reference.size() > 1024 ||
            target_reference.empty() || target_reference.size() > 1024 ||
            expected_mount_generation == 0) {
            return core::Result<bool>::Failure(RestoreError(
                core::ErrorCode::kInvalidArgument, "A bounded backup/target identity and mount generation are required."));
        }
        std::lock_guard<std::mutex> operation_lock(mutex_);
        auto manifest_result = archive_.LoadManifest(backup_reference);
        if (!manifest_result.ok()) return core::Result<bool>::Failure(manifest_result.error());
        auto validated = ValidateManifest(manifest_result.value(), limits_);
        if (!validated.ok()) return core::Result<bool>::Failure(validated.error());
        auto verified = archive_.Verify(backup_reference);
        if (!verified.ok()) return core::Result<bool>::Failure(verified.error());
        if (!verified.value()) return core::Result<bool>::Failure(RestoreError(
            core::ErrorCode::kIntegrityFailure, "Backup verification failed; recovery was not started."));
        auto fingerprint = ComputeFileRestoreManifestFingerprint(manifest_result.value(), digests_);
        if (!fingerprint.ok()) return core::Result<bool>::Failure(fingerprint.error());
        auto backup_destination = archive_.DestinationReferenceForBackup(backup_reference);
        if (!backup_destination.ok()) return core::Result<bool>::Failure(backup_destination.error());
        auto enabled = enablement_.IsRestoreEnabled(
            backup_reference, fingerprint.value(), backup_destination.value(),
            target_location, target_reference, expected_mount_generation);
        if (!enabled.ok()) return core::Result<bool>::Failure(enabled.error());
        if (!enabled.value()) return core::Result<bool>::Failure(RestoreError(
            core::ErrorCode::kUnsupportedCapability,
            "Restore transaction recovery is disabled until this exact backup and target are qualified."));
        auto opened = directories_.OpenLocationDirectory(target_location);
        if (!opened.ok()) return core::Result<bool>::Failure(opened.error());
        auto handle = std::move(opened.value());
        Fd root(handle.fd);
        handle.fd = -1;
        struct stat root_status{};
        if (root.value < 0 || handle.mount_generation != expected_mount_generation ||
            handle.lifetime.use_count() == 0 || fstat(root.value, &root_status) != 0 ||
            !S_ISDIR(root_status.st_mode) ||
            !storage::IsValidStorageMountIdentity(handle.mount_identity) ||
            !handle.mount_identity.stable_across_restart ||
            handle.mount_identity.filesystem_identity.empty() ||
            handle.mount_identity.root_device_id != static_cast<std::uint64_t>(root_status.st_dev) ||
            handle.mount_identity.root_inode_id != static_cast<std::uint64_t>(root_status.st_ino) ||
            (root_status.st_mode & (S_IWGRP | S_IWOTH)) != 0) {
            return core::Result<bool>::Failure(RestoreError(
                core::ErrorCode::kPreconditionFailed, "Restore target mount is not safely verified."));
        }
        if (flock(root.value, LOCK_EX | LOCK_NB) != 0) {
            return core::Result<bool>::Failure(RestoreError(
                core::ErrorCode::kResourceBusy, "Restore target is busy during transaction recovery.", true));
        }
        auto staging_result = staging_.OpenPrivateStagingDirectory(
            target_location, root.value, expected_mount_generation);
        if (!staging_result.ok()) return core::Result<bool>::Failure(staging_result.error());
        auto staging_handle = std::move(staging_result.value());
        Fd staging_root(staging_handle.fd);
        staging_handle.fd = -1;
        struct stat staging_status{};
        if (staging_root.value < 0 || !staging_handle.private_namespace_verified ||
            staging_handle.mount_generation != expected_mount_generation ||
            staging_handle.lifetime.use_count() == 0 ||
            fstat(staging_root.value, &staging_status) != 0 ||
            !S_ISDIR(staging_status.st_mode) || staging_status.st_dev != root_status.st_dev ||
            staging_status.st_ino == root_status.st_ino ||
            staging_status.st_uid != geteuid() || (staging_status.st_mode & 0777) != 0700) {
            return core::Result<bool>::Failure(RestoreError(
                core::ErrorCode::kUnsupportedCapability, "Verified same-filesystem restore staging is unavailable."));
        }
        if (!RecoverStaleStages(staging_root.value, root.value, handle.mount_identity.filesystem_identity)) {
            return core::Result<bool>::Failure(RestoreError(
                core::ErrorCode::kRecoveryRequired,
                "Pending file-restore transactions could not be safely reconciled.", true, true));
        }
        return core::Result<bool>::Success(true);
    } catch (...) {
        return core::Result<bool>::Failure(RestoreError(
            core::ErrorCode::kRecoveryRequired,
            "An unexpected failure interrupted file-restore transaction recovery.", true, true));
    }
}

core::Result<std::string> PosixFileRestoreService::Restore(
    const std::string& backup_reference,
    const storage::StorageLocation& target_location,
    const std::string& target_reference,
    std::uint64_t expected_mount_generation,
    const std::string& new_directory_name,
    const std::vector<std::string>& selected_paths,
    const std::string& authorization_reference) {
    bool staging_may_exist = false;
    bool publication_started = false;
    bool recovery_scan_pending = false;
    bool journal_may_exist = false;
    try {
        std::lock_guard<std::mutex> operation_lock(mutex_);
        if (backup_reference.empty() || backup_reference.size() > 1024 ||
            target_reference.empty() || target_reference.size() > 1024 ||
            expected_mount_generation == 0 || !SafeComponent(new_directory_name) ||
            authorization_reference.empty() || authorization_reference.size() > 512 ||
            limits_.chunk_bytes == 0 || limits_.chunk_bytes > kMaximumChunk ||
            limits_.max_entries == 0 || limits_.max_depth == 0 ||
            limits_.max_path_bytes == 0 || limits_.max_total_bytes == 0) {
            return core::Result<std::string>::Failure(
                RestoreError(core::ErrorCode::kInvalidArgument, "Restore request or configured limits are invalid."));
        }
    
        auto manifest_result = archive_.LoadManifest(backup_reference);
        if (!manifest_result.ok()) return core::Result<std::string>::Failure(manifest_result.error());
        auto validated = ValidateManifest(manifest_result.value(), limits_);
        if (!validated.ok()) return core::Result<std::string>::Failure(validated.error());
        auto selection = SelectEntries(validated.value(), selected_paths, limits_);
        if (!selection.ok()) return core::Result<std::string>::Failure(selection.error());
    
        auto verified = archive_.Verify(backup_reference);
        if (!verified.ok()) return core::Result<std::string>::Failure(verified.error());
        if (!verified.value()) return core::Result<std::string>::Failure(
            RestoreError(core::ErrorCode::kIntegrityFailure, "Backup verification failed; restore was not started."));
    
        auto fingerprint = ComputeFileRestoreManifestFingerprint(manifest_result.value(), digests_);
        if (!fingerprint.ok()) return core::Result<std::string>::Failure(fingerprint.error());
    
        auto target_result = directories_.OpenLocationDirectory(target_location);
        if (!target_result.ok()) return core::Result<std::string>::Failure(target_result.error());
        auto target_handle = std::move(target_result.value());
        Fd root(target_handle.fd);
        target_handle.fd = -1;
        if (root.value < 0 || target_handle.mount_generation != expected_mount_generation ||
            target_handle.lifetime.use_count() == 0) {
            return core::Result<std::string>::Failure(
                RestoreError(core::ErrorCode::kPreconditionFailed,
                             "Restore target mount identity or descriptor lease is invalid."));
        }
        struct stat root_status {};
        if (fstat(root.value, &root_status) != 0 || !S_ISDIR(root_status.st_mode) ||
            !storage::IsValidStorageMountIdentity(target_handle.mount_identity) ||
            !target_handle.mount_identity.stable_across_restart ||
            target_handle.mount_identity.filesystem_identity.empty() ||
            target_handle.mount_identity.root_device_id != static_cast<std::uint64_t>(root_status.st_dev) ||
            target_handle.mount_identity.root_inode_id != static_cast<std::uint64_t>(root_status.st_ino) ||
            (root_status.st_mode & (S_IWGRP | S_IWOTH)) != 0) {
            return core::Result<std::string>::Failure(
                RestoreError(core::ErrorCode::kPreconditionFailed,
                             "Restore target must be a directory that is not group- or world-writable."));
        }
        auto backup_destination =
            archive_.DestinationReferenceForBackup(backup_reference);
        if (!backup_destination.ok())
            return core::Result<std::string>::Failure(backup_destination.error());
        auto enabled = enablement_.IsRestoreEnabled(
            backup_reference, fingerprint.value(), backup_destination.value(),
            target_location, target_reference, expected_mount_generation);
        if (!enabled.ok()) return core::Result<std::string>::Failure(enabled.error());
        if (!enabled.value()) return core::Result<std::string>::Failure(
            RestoreError(core::ErrorCode::kUnsupportedCapability,
                         "Target mount has not passed explicit file-restore enablement validation."));
    
        // Lock the already-open target directory inode itself before consuming
        // one-time approval. Contention must not burn an otherwise valid approval.
        // A named lock file can be replaced on writable external media.
        if (flock(root.value, LOCK_EX | LOCK_NB) != 0) {
            return core::Result<std::string>::Failure(
                RestoreError(core::ErrorCode::kResourceBusy,
                             "Restore target is already locked or does not support directory locking.", true));
        }
    
        auto staging_result = staging_.OpenPrivateStagingDirectory(
            target_location, root.value, expected_mount_generation);
        if (!staging_result.ok())
            return core::Result<std::string>::Failure(staging_result.error());
        auto staging_handle = std::move(staging_result.value());
        Fd staging_root(staging_handle.fd);
        staging_handle.fd = -1;
        struct stat staging_root_status {};
        if (staging_root.value < 0 || !staging_handle.private_namespace_verified ||
            staging_handle.mount_generation != expected_mount_generation ||
            staging_handle.lifetime.use_count() == 0 ||
            fstat(staging_root.value, &staging_root_status) != 0 ||
            !S_ISDIR(staging_root_status.st_mode) ||
            staging_root_status.st_dev != root_status.st_dev ||
            (staging_root_status.st_dev == root_status.st_dev &&
             staging_root_status.st_ino == root_status.st_ino) ||
            staging_root_status.st_uid != geteuid() ||
            (staging_root_status.st_mode & 0777) != 0700) {
            return core::Result<std::string>::Failure(
                RestoreError(core::ErrorCode::kUnsupportedCapability,
                             "A verified private staging namespace on the target filesystem is required."));
        }

        // Reconcile the target before consuming the one-time grant. An
        // unresolved stage is a recovery condition, not an authorization
        // failure, and must not burn a valid user approval.
        recovery_scan_pending = true;
        if (!RecoverStaleStages(staging_root.value, root.value, target_handle.mount_identity.filesystem_identity)) return core::Result<std::string>::Failure(
            RestoreError(core::ErrorCode::kRecoveryRequired,
                         "Stale restore staging could not be safely recovered.", true, true));
        recovery_scan_pending = false;

        // A pre-existing destination is a deterministic precondition failure.
        // Check it before consuming one-time approval; RENAME_NOREPLACE below
        // remains the final race-safe guard against a concurrent creator.
        struct stat existing_target {};
        if (fstatat(root.value, new_directory_name.c_str(), &existing_target,
                    AT_SYMLINK_NOFOLLOW) == 0) {
            return core::Result<std::string>::Failure(
                RestoreError(core::ErrorCode::kResourceBusy,
                             "Restore destination already exists; existing content is never overwritten."));
        }
        if (errno != ENOENT) {
            return core::Result<std::string>::Failure(
                RestoreError(core::ErrorCode::kIoFailure,
                             "Unable to inspect the requested restore destination.", true));
        }

        auto approved = approvals_.ConsumeRestoreApproval(
            authorization_reference, backup_reference, fingerprint.value(),
            target_reference, expected_mount_generation, new_directory_name, selected_paths);
        if (!approved.ok()) return core::Result<std::string>::Failure(approved.error());
        if (!approved.value()) return core::Result<std::string>::Failure(
            RestoreError(core::ErrorCode::kAuthorizationRequired, "Exact file restore approval was not granted."));
    
        auto token = tokens_.GenerateToken();
        if (!token.ok()) return core::Result<std::string>::Failure(token.error());
        if (!SafeToken(token.value())) return core::Result<std::string>::Failure(
            RestoreError(core::ErrorCode::kInternalError, "Restore token provider returned an unsafe token."));
        const std::string stage_name = std::string(kStagePrefix) + token.value();
        const std::string journal_name = std::string(kJournalPrefix) + token.value();
        RestoreJournalRecord journal_record{};
        std::memcpy(journal_record.magic, "ADMRSTJ1", 8);
        journal_record.version = 2;
        journal_record.target_device = static_cast<std::uint64_t>(root_status.st_dev);
        journal_record.target_inode = static_cast<std::uint64_t>(root_status.st_ino);
        if (target_handle.mount_identity.filesystem_identity.empty() ||
            target_handle.mount_identity.filesystem_identity.size() >= sizeof(journal_record.filesystem_identity) ||
            stage_name.size() >= sizeof(journal_record.stage_name) ||
            new_directory_name.size() >= sizeof(journal_record.final_name)) {
            return core::Result<std::string>::Failure(
                RestoreError(core::ErrorCode::kInvalidArgument, "Restore journal identity exceeds bounds."));
        }
        std::memcpy(journal_record.filesystem_identity,
                    target_handle.mount_identity.filesystem_identity.c_str(),
                    target_handle.mount_identity.filesystem_identity.size() + 1);
        std::memcpy(journal_record.stage_name, stage_name.c_str(), stage_name.size() + 1);
        std::memcpy(journal_record.final_name, new_directory_name.c_str(), new_directory_name.size() + 1);
        Fd journal(openat(staging_root.value, journal_name.c_str(),
                          O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600));
        struct stat journal_status{};
        if (journal.value < 0 || fstat(journal.value, &journal_status) != 0 ||
            !S_ISREG(journal_status.st_mode) || journal_status.st_uid != geteuid() ||
            (journal_status.st_mode & 0777) != 0600 || journal_status.st_nlink != 1 ||
            !WriteJournalRecord(journal.value, &journal_record, 0) ||
            fsync(staging_root.value) != 0) {
            bool journal_removed = false;
            if (journal.value >= 0) {
                if (fstat(journal.value, &journal_status) == 0)
                    journal_removed = RemoveJournal(staging_root.value, journal_name, journal_status);
            } else {
                struct stat unexpected_journal{};
                journal_removed =
                    fstatat(staging_root.value, journal_name.c_str(), &unexpected_journal,
                            AT_SYMLINK_NOFOLLOW) != 0 && errno == ENOENT;
            }
            journal_may_exist = !journal_removed;
            return core::Result<std::string>::Failure(
                RestoreError(journal_removed ? core::ErrorCode::kIoFailure
                                             : core::ErrorCode::kRecoveryRequired,
                             "Unable to durably create the restore transaction journal.",
                             true, !journal_removed));
        }
        journal_may_exist = true;
        if (fault_injector_ != nullptr && fault_injector_->InterruptAfter(FileRestoreCheckpoint::kJournalCreated))
            return core::Result<std::string>::Failure(RestoreError(core::ErrorCode::kRecoveryRequired,
                "Injected interruption after durable journal creation.", true, true));
        if (mkdirat(staging_root.value, stage_name.c_str(), 0700) != 0) {
            const int mkdir_error = errno;
            const bool journal_removed = RemoveJournal(staging_root.value, journal_name, journal_status);
            journal_may_exist = !journal_removed;
            return core::Result<std::string>::Failure(
                RestoreError(journal_removed
                    ? (mkdir_error == EEXIST ? core::ErrorCode::kResourceBusy : core::ErrorCode::kIoFailure)
                    : core::ErrorCode::kRecoveryRequired,
                    "Unable to create private restore staging directory.", true, !journal_removed));
        }
        staging_may_exist = true;
        Fd stage(openat(staging_root.value, stage_name.c_str(),
                        O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW));
        if (stage.value < 0) {
            // The name may have been replaced after mkdirat(). Do not unlink
            // an entry whose identity could not be tied to this operation.
            return core::Result<std::string>::Failure(
                RestoreError(core::ErrorCode::kRecoveryRequired,
                             "Unable to open the created staging directory; its name was preserved for inspection.",
                             true, true));
        }
        struct stat stage_owner {};
        if (fchmod(stage.value, 0700) != 0 || fstat(stage.value, &stage_owner) != 0 ||
            !S_ISDIR(stage_owner.st_mode) || stage_owner.st_uid != geteuid() ||
            (stage_owner.st_mode & 0777) != 0700) {
            stage.Close();
            return core::Result<std::string>::Failure(
                RestoreError(core::ErrorCode::kRecoveryRequired,
                             "Private restore staging failed verification; the journal and stage were preserved.",
                             true, true));
        }
        journal_record.stage_device = static_cast<std::uint64_t>(stage_owner.st_dev);
        journal_record.stage_inode = static_cast<std::uint64_t>(stage_owner.st_ino);
        if (!WriteJournalRecord(journal.value, &journal_record,
                                static_cast<off_t>(sizeof(RestoreJournalRecord))) ||
            fsync(staging_root.value) != 0) {
            return core::Result<std::string>::Failure(
                RestoreError(core::ErrorCode::kRecoveryRequired,
                             "Restore staging identity could not be durably journaled.",
                             true, true));
        }
        if (fault_injector_ != nullptr && fault_injector_->InterruptAfter(FileRestoreCheckpoint::kStageIdentityJournaled))
            return core::Result<std::string>::Failure(RestoreError(core::ErrorCode::kRecoveryRequired,
                "Injected interruption after durable stage identity.", true, true));

        auto fail_and_cleanup = [&](core::Error error) {
            stage.Close();
            if (!RemoveStage(staging_root.value, stage_name, stage_owner)) {
                staging_may_exist = true;
                return core::Result<std::string>::Failure(
                    RestoreError(core::ErrorCode::kRecoveryRequired,
                                 "Restore failed and staging cleanup needs recovery: " + error.message,
                                 true, true));
            }
            staging_may_exist = false;
            if (!RemoveJournal(staging_root.value, journal_name, journal_status)) {
                journal_may_exist = true;
                return core::Result<std::string>::Failure(
                    RestoreError(core::ErrorCode::kRecoveryRequired,
                                 "Restore staging was cleaned but its journal needs recovery.",
                                 true, true));
            }
            journal_may_exist = false;
            return core::Result<std::string>::Failure(std::move(error));
        };

        // Create every directory before writing files. Parent directories are
        // explicit in the validated manifest and every open is descriptor-relative.
        for (const auto& entry : selection.value()) {
            if (entry.type != FileBackupEntryType::kDirectory) continue;
            auto parent = OpenParent(stage.value, ParentPath(entry.relative_path));
            if (!parent.ok()) return fail_and_cleanup(parent.error());
            Fd parent_fd(parent.value());
            if (mkdirat(parent_fd.value, LeafName(entry.relative_path).c_str(), 0700) != 0) {
                return fail_and_cleanup(RestoreError(
                    core::ErrorCode::kIntegrityFailure, "Unable to create selected restore directory."));
            }
        }
    
        for (const auto& entry : selection.value()) {
            if (entry.type != FileBackupEntryType::kRegularFile) continue;
            auto parent = OpenParent(stage.value, ParentPath(entry.relative_path));
            if (!parent.ok()) return fail_and_cleanup(parent.error());
            Fd parent_fd(parent.value());
            Fd output(openat(parent_fd.value, LeafName(entry.relative_path).c_str(),
                             O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600));
            if (output.value < 0) return fail_and_cleanup(RestoreError(
                core::ErrorCode::kIntegrityFailure, "Unable to create staged restore file without following links."));
    
            auto digest = digests_.CreateSha256();
            if (!digest.ok()) return fail_and_cleanup(digest.error());
            if (!digest.value()) return fail_and_cleanup(RestoreError(
                core::ErrorCode::kInternalError, "Digest provider returned no restore session."));
            std::uint64_t offset = 0;
            while (offset < entry.size_bytes) {
                const auto amount = static_cast<std::uint32_t>(
                    std::min<std::uint64_t>(limits_.chunk_bytes, entry.size_bytes - offset));
                auto bytes = archive_.ReadChunk(backup_reference, entry.relative_path, offset, amount);
                if (!bytes.ok()) return fail_and_cleanup(bytes.error());
                if (bytes.value().size() != amount) return fail_and_cleanup(RestoreError(
                    core::ErrorCode::kIntegrityFailure, "Archive returned a truncated restore chunk."));
                auto updated = digest.value()->Update(bytes.value());
                if (!updated.ok()) return fail_and_cleanup(updated.error());
                if (!updated.value() || !WriteAll(output.value, bytes.value().data(), bytes.value().size())) {
                    return fail_and_cleanup(RestoreError(
                        core::ErrorCode::kIoFailure, "Writing staged restore data failed.", true));
                }
                offset += amount;
            }
            auto actual_digest = digest.value()->Finish();
            if (!actual_digest.ok()) return fail_and_cleanup(actual_digest.error());
            if (actual_digest.value() != entry.content_digest) return fail_and_cleanup(RestoreError(
                core::ErrorCode::kIntegrityFailure, "Restored file digest does not match the approved manifest."));
            if (!ApplyFileMetadata(output.value, entry, root_status.st_uid, root_status.st_gid)) return fail_and_cleanup(RestoreError(
                core::ErrorCode::kIoFailure, "Applying safe file metadata or syncing staged data failed.", true));
        }
    
        // Apply directory metadata deepest-first, after children are complete.
        std::vector<FileBackupRecord> directories;
        for (const auto& entry : selection.value())
            if (entry.type == FileBackupEntryType::kDirectory) directories.push_back(entry);
        std::sort(directories.begin(), directories.end(), [](const auto& a, const auto& b) {
            return std::count(a.relative_path.begin(), a.relative_path.end(), '/') >
                   std::count(b.relative_path.begin(), b.relative_path.end(), '/');
        });
        for (const auto& entry : directories) {
            if (!ApplyDirectoryMetadata(stage.value, entry, root_status.st_uid, root_status.st_gid)) return fail_and_cleanup(RestoreError(
                core::ErrorCode::kIoFailure, "Applying safe directory metadata or syncing failed.", true));
        }
        struct stat current_stage_status {};
        if (fstat(stage.value, &current_stage_status) != 0 ||
            !S_ISDIR(current_stage_status.st_mode) ||
            current_stage_status.st_dev != stage_owner.st_dev ||
            current_stage_status.st_ino != stage_owner.st_ino ||
            current_stage_status.st_uid != geteuid() ||
            (current_stage_status.st_mode & 0777) != 0700 ||
            fsync(stage.value) != 0 || fsync(staging_root.value) != 0) {
            return fail_and_cleanup(RestoreError(
                core::ErrorCode::kUnsupportedCapability,
                "Private restore staging could not be verified before publication."));
        }
    
        if (fault_injector_ != nullptr && fault_injector_->InterruptAfter(FileRestoreCheckpoint::kStageDurable))
            return core::Result<std::string>::Failure(RestoreError(core::ErrorCode::kRecoveryRequired,
                "Injected interruption after staged payload durability.", true, true));

        // The stage name lives only in the provider-verified private namespace.
        // The target root is not used as a staging namespace, so untrusted
        // target-directory writers cannot substitute the source name.
        struct stat staged_name_status {};
        if (fstatat(staging_root.value, stage_name.c_str(), &staged_name_status,
                    AT_SYMLINK_NOFOLLOW) != 0 ||
            !S_ISDIR(staged_name_status.st_mode) ||
            staged_name_status.st_dev != stage_owner.st_dev ||
            staged_name_status.st_ino != stage_owner.st_ino ||
            staged_name_status.st_uid != geteuid() ||
            (staged_name_status.st_mode & 0777) != 0700) {
            return core::Result<std::string>::Failure(
                RestoreError(core::ErrorCode::kRecoveryRequired,
                             "Restore staging name changed before publication; retained data requires inspection.",
                             true, true));
        }
        // Keep the verified staging descriptor open across rename. It is
        // still needed below to verify and durably finalize the published inode.
        if (RenameNoReplace(staging_root.value, stage_name.c_str(), root.value,
                            new_directory_name.c_str()) != 0) {
            const auto code = errno == EEXIST ? core::ErrorCode::kResourceBusy :
                              errno == ENOSYS || errno == EINVAL || errno == EOPNOTSUPP ||
                              errno == ENOTSUP || errno == EXDEV ? core::ErrorCode::kUnsupportedCapability :
                              core::ErrorCode::kIoFailure;
            return fail_and_cleanup(RestoreError(
                code, "Atomic no-overwrite restore publication failed.", true));
        }
        staging_may_exist = false;
        publication_started = true;
        if (fault_injector_ != nullptr && fault_injector_->InterruptAfter(FileRestoreCheckpoint::kPublished))
            return core::Result<std::string>::Failure(RestoreError(core::ErrorCode::kRecoveryRequired,
                "Injected interruption immediately after atomic publication.", true, true));
        // Keep the original staging descriptor open across rename. Apply
        // ownership and mode through that descriptor, never by reopening a
        // caller-writable name that could have been substituted after publish.
        if (fsync(staging_root.value) != 0 || fsync(root.value) != 0)
            return core::Result<std::string>::Failure(RestoreError(core::ErrorCode::kRecoveryRequired,
                "Restore publication directory sync needs recovery.", true, true));
        if (fault_injector_ != nullptr && fault_injector_->InterruptAfter(FileRestoreCheckpoint::kPublicationDurable))
            return core::Result<std::string>::Failure(RestoreError(core::ErrorCode::kRecoveryRequired,
                "Injected interruption after publication directory sync.", true, true));
        if (((stage_owner.st_uid != root_status.st_uid ||
              stage_owner.st_gid != root_status.st_gid) &&
             fchown(stage.value, root_status.st_uid, root_status.st_gid) != 0) ||
            fchmod(stage.value, 0700) != 0) {
            return core::Result<std::string>::Failure(
                RestoreError(core::ErrorCode::kRecoveryRequired,
                             "Restore is published but target-root ownership/permissions need recovery.",
                             true, true));
        }
        struct stat published_status {};
        struct stat published_name_status {};
        if (fstat(stage.value, &published_status) != 0 ||
            !S_ISDIR(published_status.st_mode) ||
            published_status.st_dev != stage_owner.st_dev ||
            published_status.st_ino != stage_owner.st_ino ||
            published_status.st_uid != root_status.st_uid ||
            published_status.st_gid != root_status.st_gid ||
            (published_status.st_mode & 0777) != 0700 ||
            fsync(stage.value) != 0 ||
            fsync(root.value) != 0 ||
            fstatat(root.value, new_directory_name.c_str(), &published_name_status,
                    AT_SYMLINK_NOFOLLOW) != 0 ||
            !S_ISDIR(published_name_status.st_mode) ||
            published_name_status.st_dev != published_status.st_dev ||
            published_name_status.st_ino != published_status.st_ino) {
            return core::Result<std::string>::Failure(
                RestoreError(core::ErrorCode::kRecoveryRequired,
                             "Restore is published but its destination name no longer identifies the restored inode.",
                             true, true));
        }
        if (fault_injector_ != nullptr && fault_injector_->InterruptAfter(FileRestoreCheckpoint::kFinalized))
            return core::Result<std::string>::Failure(RestoreError(core::ErrorCode::kRecoveryRequired,
                "Injected interruption after published tree finalization.", true, true));
        if (!RemoveJournal(staging_root.value, journal_name, journal_status)) {
            journal_may_exist = true;
            return core::Result<std::string>::Failure(
                RestoreError(core::ErrorCode::kRecoveryRequired,
                             "Restore was published but its durable journal could not be retired.",
                             true, true));
        }
        journal_may_exist = false;
        // This checkpoint is deliberately after unlink + parent-directory fsync:
        // a restart must treat the published tree as committed even though no
        // transaction record remains to reconcile.
        if (fault_injector_ != nullptr && fault_injector_->InterruptAfter(FileRestoreCheckpoint::kJournalRetired))
            return core::Result<std::string>::Failure(RestoreError(core::ErrorCode::kRecoveryRequired,
                "Injected interruption after durable journal retirement; published data remains committed.", true, true));
        auto published_result =
            core::Result<std::string>::Success(new_directory_name);
        publication_started = false;
        return published_result;
        } catch (...) {
        const bool recovery_required =
            staging_may_exist || publication_started || recovery_scan_pending || journal_may_exist;
        return core::Result<std::string>::Failure(
            RestoreError(recovery_required ? core::ErrorCode::kRecoveryRequired
                                           : core::ErrorCode::kInternalError,
                         recovery_required
                             ? "An unexpected failure interrupted restore or staging recovery; retained data requires a recovery scan."
                             : "An unexpected provider or allocation failure interrupted file restore.",
                         recovery_required, recovery_required));
    }
}

}  // namespace adamz::backup
