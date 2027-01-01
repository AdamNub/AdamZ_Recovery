#include "adamz/diagnostics/posix_pstore_collector.h"
#include "adamz/diagnostics/posix_boot_diagnostics_store.h"

#include <cerrno>
#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <sys/file.h>
#include <cstdlib>
#include <climits>
#include <memory>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <utility>

namespace adamz::diagnostics {
namespace {
constexpr std::size_t kMaxFiles = 16;
constexpr std::uint64_t kMaxFileBytes = 512ULL * 1024ULL;
constexpr std::uint64_t kMaxCaptureBytes = 2ULL * 1024ULL * 1024ULL;
constexpr char kActiveLog[] = "boot-diagnostics.bin";
constexpr char kDiagnosticsLock[] = "boot-diagnostics.lock";
constexpr std::size_t kMaxName = 96;

struct Fd {
    explicit Fd(int fd = -1) : value(fd) {}
    ~Fd() { if (value >= 0) close(value); }
    Fd(const Fd&) = delete;
    Fd& operator=(const Fd&) = delete;
    int value;
};
struct DirectoryStream {
    explicit DirectoryStream(DIR* stream = nullptr) : value(stream) {}
    ~DirectoryStream() { if (value != nullptr) closedir(value); }
    DirectoryStream(const DirectoryStream&) = delete;
    DirectoryStream& operator=(const DirectoryStream&) = delete;
    DIR* value;
};

bool SafeName(const char* name) {
    if (name == nullptr) return false;
    const std::size_t n = std::strlen(name);
    if (n == 0 || n > kMaxName || name[0] == '.') return false;
    for (std::size_t i = 0; i < n; ++i) {
        const char c = name[i];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.'))
            return false;
    }
    return true;
}

bool IsPstoreRecord(const char* name) {
    if (!SafeName(name)) return false;
    return std::strncmp(name, "console-ramoops", 15) == 0 ||
           std::strncmp(name, "dmesg-ramoops", 13) == 0 ||
           std::strncmp(name, "pmsg-ramoops", 12) == 0 ||
           std::strncmp(name, "ftrace-ramoops", 14) == 0 ||
           std::strncmp(name, "dmesg-erst", 10) == 0;
}

bool WriteAll(int fd, const char* data, std::size_t size) {
    std::size_t done = 0;
    while (done < size) {
        const ssize_t n = write(fd, data + done, size - done);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return false;
        done += static_cast<std::size_t>(n);
    }
    return true;
}

bool IsArchivedPstoreName(const char* name) {
    return name != nullptr && std::strncmp(name, "pstore-", 7) == 0 &&
           std::strstr(name, ".log") != nullptr;
}
bool ArchiveBytes(int dirfd, std::uint64_t* total) {
    *total = 0;
    const int duplicate = fcntl(dirfd, F_DUPFD_CLOEXEC, 0);
    if (duplicate < 0) return false;
    DirectoryStream stream(fdopendir(duplicate));
    if (stream.value == nullptr) { close(duplicate); return false; }
    for (;;) {
        errno = 0;
        dirent* entry = readdir(stream.value);
        if (entry == nullptr) return errno == 0;
        if (!IsArchivedPstoreName(entry->d_name)) continue;
        struct stat st{};
        if (fstatat(dirfd, entry->d_name, &st, AT_SYMLINK_NOFOLLOW) != 0 ||
            !S_ISREG(st.st_mode) || st.st_uid != geteuid() ||
            st.st_nlink != 1 || (st.st_mode & 0077) != 0 || st.st_size < 0)
            return false;
        *total += static_cast<std::uint64_t>(st.st_size);
    }
}
bool EvictOldestPstore(int dirfd) {
    const int duplicate = fcntl(dirfd, F_DUPFD_CLOEXEC, 0);
    if (duplicate < 0) return false;
    DirectoryStream stream(fdopendir(duplicate));
    if (stream.value == nullptr) { close(duplicate); return false; }
    char oldest[192]{};
    unsigned long long oldest_time = ULLONG_MAX;
    for (;;) {
        errno = 0;
        dirent* entry = readdir(stream.value);
        if (entry == nullptr) { if (errno != 0) return false; break; }
        if (!IsArchivedPstoreName(entry->d_name)) continue;
        char* end = nullptr;
        const unsigned long long stamp = std::strtoull(entry->d_name + 7, &end, 10);
        if (end == entry->d_name + 7 || *end != '-') continue;
        struct stat st{};
        if (fstatat(dirfd, entry->d_name, &st, AT_SYMLINK_NOFOLLOW) != 0 ||
            !S_ISREG(st.st_mode) || st.st_uid != geteuid() ||
            st.st_nlink != 1 || (st.st_mode & 0077) != 0) return false;
        if (stamp < oldest_time && std::strlen(entry->d_name) < sizeof(oldest)) {
            oldest_time = stamp;
            std::strcpy(oldest, entry->d_name);
        }
    }
    if (oldest[0] == '\0') return false;
    struct stat st{};
    if (fstatat(dirfd, oldest, &st, AT_SYMLINK_NOFOLLOW) != 0 ||
        !S_ISREG(st.st_mode) || st.st_uid != geteuid() || st.st_nlink != 1 ||
        (st.st_mode & 0077) != 0 || unlinkat(dirfd, oldest, 0) != 0) return false;
    return fsync(dirfd) == 0;
}
bool AllDigits(const char* begin, const char* end) {
    if (begin == nullptr || end == nullptr || begin >= end) return false;
    for (const char* p = begin; p != end; ++p)
        if (*p < '0' || *p > '9') return false;
    return true;
}

// Reconcile crash-left snapshots. New temporary names encode the intended
// final identity and exact byte count. A complete, private, synced record is
// published; an incomplete or legacy temporary is removed as an unpublished
// partial. A temp left after linkat is removed only after inode identity is
// checked against the already-published final name.
bool RemoveStalePstoreTemps(int dirfd) {
    const int duplicate = fcntl(dirfd, F_DUPFD_CLOEXEC, 0);
    if (duplicate < 0) return false;
    DirectoryStream stream(fdopendir(duplicate));
    if (stream.value == nullptr) { close(duplicate); return false; }
    bool changed = false;
    for (;;) {
        errno = 0;
        dirent* entry = readdir(stream.value);
        if (entry == nullptr) {
            if (errno != 0) return false;
            break;
        }
        const char* name = entry->d_name;
        if (std::strncmp(name, ".pstore-tmp-", 12) != 0) continue;
        struct stat temp_stat{};
        if (fstatat(dirfd, name, &temp_stat, AT_SYMLINK_NOFOLLOW) != 0 ||
            !S_ISREG(temp_stat.st_mode) || temp_stat.st_uid != geteuid() ||
            temp_stat.st_nlink != 1 || (temp_stat.st_mode & 0077) != 0 ||
            temp_stat.st_size <= 0) return false;

        const char* timestamp_begin = name + 12;
        const char* first = std::strchr(timestamp_begin, '-');
        const char* second = first == nullptr ? nullptr : std::strchr(first + 1, '-');
        const char* last = std::strrchr(name, '-');
        bool valid = first != nullptr && second != nullptr && last != nullptr &&
                     second < last && AllDigits(timestamp_begin, first) &&
                     AllDigits(first + 1, second) && AllDigits(last + 1, name + std::strlen(name));
        if (valid) {
            const std::string source_name(second + 1,
                                          static_cast<std::size_t>(last - (second + 1)));
            char* time_end = nullptr;
            char* size_end = nullptr;
            const unsigned long long timestamp = std::strtoull(timestamp_begin, &time_end, 10);
            const unsigned long long expected_size = std::strtoull(last + 1, &size_end, 10);
            valid = time_end == first && size_end == name + std::strlen(name) &&
                    timestamp != 0 && expected_size > 0 &&
                    expected_size <= kMaxFileBytes &&
                    static_cast<std::uint64_t>(temp_stat.st_size) == expected_size &&
                    IsPstoreRecord(source_name.c_str());
            if (valid) {
                Fd temp(openat(dirfd, name, O_RDWR | O_CLOEXEC | O_NOFOLLOW));
                struct stat opened{};
                valid = temp.value >= 0 && fstat(temp.value, &opened) == 0 &&
                        opened.st_dev == temp_stat.st_dev &&
                        opened.st_ino == temp_stat.st_ino &&
                        opened.st_nlink == 1 && fsync(temp.value) == 0;
                if (valid) {
                    char final_name[192]{};
                    const int length = std::snprintf(final_name, sizeof(final_name),
                        "pstore-%llu-%s.log", timestamp, source_name.c_str());
                    valid = length > 0 && static_cast<std::size_t>(length) < sizeof(final_name);
                    if (valid && linkat(dirfd, name, dirfd, final_name, 0) != 0) {
                        if (errno != EEXIST) return false;
                        struct stat final_stat{};
                        if (fstatat(dirfd, final_name, &final_stat, AT_SYMLINK_NOFOLLOW) != 0 ||
                            !S_ISREG(final_stat.st_mode) ||
                            final_stat.st_dev != temp_stat.st_dev ||
                            final_stat.st_ino != temp_stat.st_ino) valid = false;
                    }
                }
            }
        }
        // Invalid/incomplete legacy temps are unpublished partial records.
        // Complete temps are retained only when the encoded metadata matches.
        if (unlinkat(dirfd, name, 0) != 0) return false;
        changed = true;
    }
    return !changed || fsync(dirfd) == 0;
}

bool MakeArchiveRoom(int dirfd, std::uint64_t incoming) {
    if (incoming > kMaxCaptureBytes) return false;
    for (;;) {
        std::uint64_t used = 0;
        if (!ArchiveBytes(dirfd, &used)) return false;
        if (used <= kMaxCaptureBytes - incoming) return true;
        if (!EvictOldestPstore(dirfd)) return false;
    }
}

bool CopyRecord(int source_dir, int destination_dir, const char* name,
                std::uint64_t timestamp, std::size_t index,
                std::uint64_t remaining, std::uint64_t& copied,
                bool& truncated) {
    copied = 0;
    truncated = false;
    Fd source(openat(source_dir, name, O_RDONLY | O_CLOEXEC | O_NOFOLLOW));
    if (source.value < 0) return false;
    struct stat st{};
    if (fstat(source.value, &st) != 0 || !S_ISREG(st.st_mode) ||
        st.st_uid != geteuid() || st.st_nlink != 1 || st.st_size <= 0)
        return false;

    const std::uint64_t source_size = static_cast<std::uint64_t>(st.st_size);
    // A pstore snapshot is one diagnostic record. Never publish a prefix:
    // if it cannot fit as a complete record, leave the source untouched and
    // report it as skipped. This keeps retention record-atomic.
    if (source_size == 0 || source_size > kMaxFileBytes ||
        source_size > remaining) return false;
    const std::uint64_t amount = source_size;
    if (!MakeArchiveRoom(destination_dir, amount)) return false;

    char final_name[192]{};
    char temporary_name[224]{};
    const int final_len = std::snprintf(final_name, sizeof(final_name),
        "pstore-%llu-%s.log", static_cast<unsigned long long>(timestamp), name);
    const int temp_len = std::snprintf(temporary_name, sizeof(temporary_name),
        ".pstore-tmp-%llu-%zu-%s-%llu",
        static_cast<unsigned long long>(timestamp), index, name,
        static_cast<unsigned long long>(amount));
    if (final_len <= 0 || static_cast<std::size_t>(final_len) >= sizeof(final_name) ||
        temp_len <= 0 || static_cast<std::size_t>(temp_len) >= sizeof(temporary_name))
        return false;

    Fd output(openat(destination_dir, temporary_name,
        O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600));
    if (output.value < 0) return false;

    char buffer[8192];
    std::uint64_t left = amount;
    bool ok = true;
    while (left > 0) {
        const std::size_t wanted = left < sizeof(buffer)
                                       ? static_cast<std::size_t>(left)
                                       : sizeof(buffer);
        ssize_t n = read(source.value, buffer, wanted);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0 || !WriteAll(output.value, buffer, static_cast<std::size_t>(n))) {
            ok = false;
            break;
        }
        left -= static_cast<std::uint64_t>(n);
    }
    struct stat source_after{}, output_stat{};
    if (ok) ok = fstat(source.value, &source_after) == 0 &&
                 source_after.st_dev == st.st_dev &&
                 source_after.st_ino == st.st_ino &&
                 source_after.st_size == st.st_size &&
                 source_after.st_uid == geteuid() && source_after.st_nlink == 1;
    if (ok) ok = fstat(output.value, &output_stat) == 0 &&
                 S_ISREG(output_stat.st_mode) && output_stat.st_uid == geteuid() &&
                 output_stat.st_nlink == 1 && (output_stat.st_mode & 0077) == 0;
    if (ok) ok = fsync(output.value) == 0;
    if (ok) {
        // linkat fails if the final name already exists; never overwrite an
        // earlier snapshot captured during the same second.
        ok = linkat(destination_dir, temporary_name,
                    destination_dir, final_name, 0) == 0;
    }
    if (unlinkat(destination_dir, temporary_name, 0) != 0) ok = false;
    if (ok) {
        copied = amount;
        if (fsync(destination_dir) != 0) ok = false;
    }
    return ok;
}
}  // namespace

PosixPstoreCollector::PosixPstoreCollector(std::string pstore_directory,
                                           std::string archive_directory)
    : pstore_directory_(std::move(pstore_directory)),
      archive_directory_(std::move(archive_directory)) {}

PstoreCaptureReport PosixPstoreCollector::Capture(
        std::uint64_t capture_timestamp) const try {
    PstoreCaptureReport report;
    if (capture_timestamp == 0 || archive_directory_.empty()) return report;

    // Open and reconcile the archive first. This also enforces the pstore
    // allocation when this kernel exposes no pstore source at all.
    Fd destination(open(archive_directory_.c_str(),
                        O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW));
    if (destination.value < 0) return report;
    struct stat destination_stat{};
    if (fstat(destination.value, &destination_stat) != 0 ||
        !S_ISDIR(destination_stat.st_mode) ||
        destination_stat.st_uid != geteuid() ||
        (destination_stat.st_mode & 0077) != 0) return report;
    report.destination_available = true;

    Fd lock(openat(destination.value, kDiagnosticsLock,
                   O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0600));
    struct stat lock_stat{};
    if (lock.value < 0 || fstat(lock.value, &lock_stat) != 0 ||
        !S_ISREG(lock_stat.st_mode) || lock_stat.st_uid != geteuid() ||
        lock_stat.st_nlink != 1 || (lock_stat.st_mode & 0077) != 0 ||
        flock(lock.value, LOCK_EX) != 0) return report;
    if (!RemoveStalePstoreTemps(destination.value) ||
        !MakeArchiveRoom(destination.value, 0)) return report;

    struct stat active_log{};
    if (fstatat(destination.value, kActiveLog, &active_log, AT_SYMLINK_NOFOLLOW) == 0) {
        if (!S_ISREG(active_log.st_mode) || active_log.st_uid != geteuid() ||
            active_log.st_nlink != 1 || (active_log.st_mode & 0077) != 0 ||
            active_log.st_size < 0 ||
            static_cast<std::uint64_t>(active_log.st_size) >
                PosixBootDiagnosticsStore::kDefaultMaxFileBytes) return report;
    } else if (errno != ENOENT) return report;

    if (pstore_directory_.empty()) return report;
    Fd source(open(pstore_directory_.c_str(),
                   O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW));
    if (source.value < 0) return report;
    struct stat source_directory_stat{};
    if (fstat(source.value, &source_directory_stat) != 0 ||
        !S_ISDIR(source_directory_stat.st_mode) ||
        source_directory_stat.st_uid != geteuid() ||
        (source_directory_stat.st_mode & 0022) != 0) return report;
    report.source_available = true;

    const int duplicate = fcntl(source.value, F_DUPFD_CLOEXEC, 0);
    if (duplicate < 0) return report;
    DirectoryStream stream(fdopendir(duplicate));
    if (stream.value == nullptr) {
        close(duplicate);
        return report;
    }

    std::size_t index = 0;
    for (;;) {
        errno = 0;
        dirent* entry = readdir(stream.value);
        if (entry == nullptr) {
            // An enumeration error is not equivalent to an empty pstore.
            if (errno != 0) ++report.files_skipped;
            break;
        }
        if (!IsPstoreRecord(entry->d_name)) continue;
        ++report.files_seen;
        if (index >= kMaxFiles ||
            report.bytes_preserved >= kMaxCaptureBytes) {
            ++report.files_skipped;
            continue;
        }
        std::uint64_t copied = 0;
        bool truncated = false;
        const std::uint64_t remaining =
            kMaxCaptureBytes - report.bytes_preserved;
        if (CopyRecord(source.value, destination.value, entry->d_name,
                       capture_timestamp, index, remaining, copied, truncated)) {
            ++report.files_preserved;
            report.bytes_preserved += copied;
            if (truncated) ++report.files_truncated;
        } else {
            ++report.files_skipped;
        }
        ++index;
    }
    (void)flock(lock.value, LOCK_UN);
    return report;
} catch (...) {
    // The collector is best-effort and must never propagate allocation or
    // library exceptions into recovery startup.
    return {};
}
}  // namespace adamz::diagnostics
