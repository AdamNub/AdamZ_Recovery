#include "adamz/storage/posix_safe_file_ops.h"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <linux/fs.h>
#include <sys/syscall.h>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

namespace adamz::storage {
namespace {

constexpr std::size_t kCopyBufferSize = 32 * 1024;
constexpr std::size_t kMaxEntryNameLength = 255;

core::Error MakeError(core::ErrorCode code, const std::string& message) {
    return {code, message, "posix-safe-file-ops", false, false};
}

bool IsSafeDirectName(const std::string& name) {
    if (name.empty() || name.size() > kMaxEntryNameLength || name == "." || name == "..") {
        return false;
    }
    return std::all_of(name.begin(), name.end(), [](unsigned char c) {
        return c >= 0x20 && c != 0x7f && c != '/' && c != '\\';
    });
}

bool WriteAll(int fd, const char* data, std::size_t size) {
    while (size > 0) {
        const ssize_t n = write(fd, data, size);
        if (n < 0) {
            if (errno == EINTR) continue;
            return false;
        }
        if (n == 0) return false;
        data += n;
        size -= static_cast<std::size_t>(n);
    }
    return true;
}

bool TargetDoesNotExist(int dir_fd, const std::string& name) {
    struct stat st {};
    if (fstatat(dir_fd, name.c_str(), &st, AT_SYMLINK_NOFOLLOW) == 0) return false;
    return errno == ENOENT;
}

bool RenameNoReplaceAt(int old_dir_fd, const std::string& old_name,
                       int new_dir_fd, const std::string& new_name) {
#if defined(SYS_renameat2)
    return syscall(SYS_renameat2, old_dir_fd, old_name.c_str(),
                   new_dir_fd, new_name.c_str(), RENAME_NOREPLACE) == 0;
#else
    (void)old_dir_fd;
    (void)old_name;
    (void)new_dir_fd;
    (void)new_name;
    errno = ENOTSUP;
    return false;
#endif
}

std::string UniqueQuarantineName() {
    static std::atomic<std::uint64_t> counter{0};
    const auto sequence = counter.fetch_add(1, std::memory_order_relaxed) + 1;
    return ".adamz-delete-" + std::to_string(static_cast<unsigned long>(getpid())) +
           "-" + std::to_string(sequence);
}

bool MakeUniqueTempFileAt(int dir_fd, std::string& temp_name, int& out_fd) {
    static std::atomic<std::uint64_t> counter{0};
    const unsigned long pid = static_cast<unsigned long>(getpid());
    for (int attempt = 0; attempt < 32; ++attempt) {
        const std::uint64_t sequence = counter.fetch_add(1, std::memory_order_relaxed) + 1;
        temp_name = ".adamz-copy-" + std::to_string(pid) + "-" + std::to_string(sequence);
        const int fd = openat(dir_fd, temp_name.c_str(),
                              O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW,
                              S_IRUSR | S_IWUSR);
        if (fd >= 0) {
            out_fd = fd;
            return true;
        }
        if (errno != EEXIST) return false;
    }
    return false;
}

}  // namespace

core::Result<std::uint64_t> SafeCopyFileAt(int src_dir_fd,
                                           const std::string& src_name,
                                           int dst_dir_fd,
                                           const std::string& dst_name,
                                           bool user_confirmed,
                                           bool allow_overwrite,
                                           std::uint64_t max_bytes) {
    if (!user_confirmed) {
        return core::Result<std::uint64_t>::Failure(
            MakeError(core::ErrorCode::kAuthorizationRequired,
                      "Trusted Core authorization is required for file mutation"));
    }
    // A caller-controlled boolean is not a trusted, scope-bound approval.
    // Keep the low-level mutation path disabled until it is wired to Core's
    // one-time AuthorizationRegistry and trusted local-presence provider.
    return core::Result<std::uint64_t>::Failure(
        MakeError(core::ErrorCode::kUnsupportedCapability,
                  "File mutation is disabled until trusted Core approval is integrated"));
    if (src_dir_fd < 0 || dst_dir_fd < 0 ||
        !IsSafeDirectName(src_name) || !IsSafeDirectName(dst_name) ||
        max_bytes == 0 || max_bytes > kMaxSafeFileCopyBytes) {
        return core::Result<std::uint64_t>::Failure(
            MakeError(core::ErrorCode::kInvalidArgument, "Invalid copy arguments"));
    }
    if (allow_overwrite) {
        return core::Result<std::uint64_t>::Failure(
            MakeError(core::ErrorCode::kUnsupportedCapability,
                      "Atomic replacement is disabled until a race-safe replacement policy is available"));
    }
    if (src_dir_fd == dst_dir_fd && src_name == dst_name) {
        return core::Result<std::uint64_t>::Failure(
            MakeError(core::ErrorCode::kInvalidArgument, "Source and destination are identical"));
    }
    if (!TargetDoesNotExist(dst_dir_fd, dst_name)) {
        return core::Result<std::uint64_t>::Failure(
            MakeError(core::ErrorCode::kPolicyDenied,
                      "Destination already exists or is not a regular file"));
    }

    const int src_fd = openat(src_dir_fd, src_name.c_str(),
                              O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
    if (src_fd < 0) {
        return core::Result<std::uint64_t>::Failure(
            MakeError(core::ErrorCode::kTargetNotFound, "Failed to open source file safely"));
    }

    struct stat src_st {};
    if (fstat(src_fd, &src_st) != 0 || !S_ISREG(src_st.st_mode) ||
        src_st.st_nlink != 1 ||
        src_st.st_size < 0 || static_cast<std::uint64_t>(src_st.st_size) > max_bytes) {
        close(src_fd);
        return core::Result<std::uint64_t>::Failure(
            MakeError(core::ErrorCode::kPreconditionFailed,
                      "Source is not a unique regular file within size limits"));
    }

    std::string temp_name;
    int dst_fd = -1;
    if (!MakeUniqueTempFileAt(dst_dir_fd, temp_name, dst_fd)) {
        close(src_fd);
        return core::Result<std::uint64_t>::Failure(
            MakeError(core::ErrorCode::kIoFailure, "Failed to create staging file"));
    }

    std::vector<char> buffer(kCopyBufferSize);
    std::uint64_t total = 0;
    bool copy_ok = true;
    while (copy_ok) {
        const ssize_t n = read(src_fd, buffer.data(), buffer.size());
        if (n < 0) {
            if (errno == EINTR) continue;
            copy_ok = false;
            break;
        }
        if (n == 0) break;
        const std::uint64_t chunk = static_cast<std::uint64_t>(n);
        if (chunk > max_bytes - total) {
            copy_ok = false;
            break;
        }
        if (!WriteAll(dst_fd, buffer.data(), static_cast<std::size_t>(n))) {
            copy_ok = false;
            break;
        }
        total += chunk;
    }

    const bool sync_ok = copy_ok && fsync(dst_fd) == 0;
    const bool close_dst_ok = close(dst_fd) == 0;
    close(src_fd);

    if (!sync_ok || !close_dst_ok) {
        // adamz-audit-allow: SA-SYS-001 reason=best-effort staging cleanup after write/fsync failure
        (void)unlinkat(dst_dir_fd, temp_name.c_str(), 0);
        return core::Result<std::uint64_t>::Failure(
            MakeError(core::ErrorCode::kIoFailure, "Failed to write or sync destination file"));
    }

    // linkat publishes without replacing a destination created after our initial
    // check. Once this succeeds, the destination is committed: failure to remove
    // the extra staging name must not be reported as a failed copy (the caller
    // could otherwise retry while the final file is already present).
    if (linkat(dst_dir_fd, temp_name.c_str(), dst_dir_fd, dst_name.c_str(), 0) != 0) {
        const int saved_errno = errno;
        // adamz-audit-allow: SA-SYS-001 reason=best-effort staging cleanup after linkat failure
        (void)unlinkat(dst_dir_fd, temp_name.c_str(), 0);
        errno = saved_errno;
        return core::Result<std::uint64_t>::Failure(
            MakeError(core::ErrorCode::kIoFailure, "Failed to publish destination file"));
    }

    // A failed unlink leaves only a private, uniquely named staging hardlink.
    // The published destination remains valid and must be reported as success.
    // adamz-audit-allow: SA-SYS-001 reason=post-linkat staging cleanup must not roll back committed copy
    (void)unlinkat(dst_dir_fd, temp_name.c_str(), 0);

    if (fsync(dst_dir_fd) != 0) {
        return core::Result<std::uint64_t>::Failure(
            MakeError(core::ErrorCode::kIoFailure,
                      "Destination was published but directory durability is uncertain"));
    }
    return core::Result<std::uint64_t>::Success(total);
}

core::Result<bool> SafeMoveFileAt(int src_dir_fd,
                                  const std::string& src_name,
                                  int dst_dir_fd,
                                  const std::string& dst_name,
                                  bool user_confirmed,
                                  bool allow_overwrite) {
    if (!user_confirmed) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kAuthorizationRequired,
                      "Trusted Core authorization is required for file mutation"));
    }
    // A caller-controlled boolean is not a trusted, scope-bound approval.
    // Keep the low-level mutation path disabled until it is wired to Core's
    // one-time AuthorizationRegistry and trusted local-presence provider.
    return core::Result<bool>::Failure(
        MakeError(core::ErrorCode::kUnsupportedCapability,
                  "File mutation is disabled until trusted Core approval is integrated"));
    if (src_dir_fd < 0 || dst_dir_fd < 0 ||
        !IsSafeDirectName(src_name) || !IsSafeDirectName(dst_name) ||
        (src_dir_fd == dst_dir_fd && src_name == dst_name)) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kInvalidArgument, "Invalid move arguments"));
    }
    if (allow_overwrite) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kUnsupportedCapability,
                      "Atomic replacement is disabled until a race-safe replacement policy is available"));
    }

    const int src_fd = openat(src_dir_fd, src_name.c_str(),
                              O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
    if (src_fd < 0) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kPreconditionFailed, "Source file cannot be opened safely"));
    }
    struct stat before {};
    const bool source_ok = fstat(src_fd, &before) == 0 && S_ISREG(before.st_mode);
    if (!source_ok) {
        close(src_fd);
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kPreconditionFailed, "Source entry is not a regular file"));
    }

    if (!RenameNoReplaceAt(src_dir_fd, src_name, dst_dir_fd, dst_name)) {
        const int saved_errno = errno;
        close(src_fd);
        return core::Result<bool>::Failure(
            MakeError(saved_errno == EEXIST ? core::ErrorCode::kPolicyDenied
                                            : core::ErrorCode::kIoFailure,
                      saved_errno == EEXIST ? "Destination already exists"
                                            : "Atomic no-replace move is unavailable or failed"));
    }

    struct stat after {};
    const bool same_source = fstatat(dst_dir_fd, dst_name.c_str(), &after,
                                     AT_SYMLINK_NOFOLLOW) == 0 &&
                             S_ISREG(after.st_mode) && before.st_dev == after.st_dev &&
                             before.st_ino == after.st_ino;
    close(src_fd);
    if (!same_source) {
        // A concurrent source-name replacement must not be silently moved.
        RenameNoReplaceAt(dst_dir_fd, dst_name, src_dir_fd, src_name);
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kIntegrityFailure,
                      "Moved entry identity changed; attempted safe rollback"));
    }

    const bool sync_ok = fsync(dst_dir_fd) == 0 &&
                         (src_dir_fd == dst_dir_fd || fsync(src_dir_fd) == 0);
    if (!sync_ok) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kIoFailure, "Failed to sync directories after move"));
    }
    return core::Result<bool>::Success(true);
}

core::Result<bool> SafeDeleteFileAt(int dir_fd,
                                    const std::string& entry_name,
                                    bool user_confirmed) {
    if (!user_confirmed) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kAuthorizationRequired,
                      "Trusted Core authorization is required for file mutation"));
    }
    // A caller-controlled boolean is not a trusted, scope-bound approval.
    // Keep the low-level mutation path disabled until it is wired to Core's
    // one-time AuthorizationRegistry and trusted local-presence provider.
    return core::Result<bool>::Failure(
        MakeError(core::ErrorCode::kUnsupportedCapability,
                  "File mutation is disabled until trusted Core approval is integrated"));
    if (dir_fd < 0 || !IsSafeDirectName(entry_name)) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kInvalidArgument, "Invalid delete arguments"));
    }

    const int source_fd = openat(dir_fd, entry_name.c_str(),
                                 O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
    if (source_fd < 0) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kTargetNotFound, "Target file cannot be opened safely"));
    }
    struct stat before {};
    const bool source_ok = fstat(source_fd, &before) == 0 && S_ISREG(before.st_mode);
    if (!source_ok) {
        close(source_fd);
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kPolicyDenied,
                      "Refusing to delete symlink, directory, or special file"));
    }

    std::string quarantine;
    bool moved = false;
    for (int attempt = 0; attempt < 32; ++attempt) {
        quarantine = UniqueQuarantineName();
        if (RenameNoReplaceAt(dir_fd, entry_name, dir_fd, quarantine)) {
            moved = true;
            break;
        }
        if (errno != EEXIST) break;
    }
    if (!moved) {
        close(source_fd);
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kIoFailure, "Failed to quarantine target for safe deletion"));
    }

    struct stat after {};
    const bool same_source = fstatat(dir_fd, quarantine.c_str(), &after,
                                     AT_SYMLINK_NOFOLLOW) == 0 &&
                             S_ISREG(after.st_mode) && before.st_dev == after.st_dev &&
                             before.st_ino == after.st_ino;
    close(source_fd);
    if (!same_source) {
        RenameNoReplaceAt(dir_fd, quarantine, dir_fd, entry_name);
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kIntegrityFailure,
                      "Target identity changed; attempted safe rollback"));
    }

    if (unlinkat(dir_fd, quarantine.c_str(), 0) != 0 || fsync(dir_fd) != 0) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kIoFailure,
                      "Deletion or directory sync failed; quarantine may remain"));
    }
    return core::Result<bool>::Success(true);
}

}  // namespace adamz::storage
