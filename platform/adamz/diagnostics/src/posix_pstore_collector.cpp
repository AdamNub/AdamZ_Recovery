#include "adamz/diagnostics/posix_pstore_collector.h"

#include <cerrno>
#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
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
        st.st_size <= 0) return false;

    const std::uint64_t source_size = static_cast<std::uint64_t>(st.st_size);
    const std::uint64_t limit = source_size < kMaxFileBytes
                                    ? source_size : kMaxFileBytes;
    const std::uint64_t amount = limit < remaining ? limit : remaining;
    truncated = amount < source_size;
    if (amount == 0) return false;

    char final_name[192]{};
    char temporary_name[224]{};
    const int final_len = std::snprintf(final_name, sizeof(final_name),
        "pstore-%llu-%s.log", static_cast<unsigned long long>(timestamp), name);
    const int temp_len = std::snprintf(temporary_name, sizeof(temporary_name),
        ".pstore-tmp-%ld-%zu", static_cast<long>(getpid()), index);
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
    if (capture_timestamp == 0 || pstore_directory_.empty() ||
        archive_directory_.empty()) return report;

    Fd source(open(pstore_directory_.c_str(),
                   O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW));
    if (source.value < 0) return report;
    report.source_available = true;

    Fd destination(open(archive_directory_.c_str(),
                        O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW));
    if (destination.value < 0) return report;
    struct stat destination_stat{};
    if (fstat(destination.value, &destination_stat) != 0 ||
        !S_ISDIR(destination_stat.st_mode) ||
        destination_stat.st_uid != geteuid() ||
        (destination_stat.st_mode & 0077) != 0) return report;
    report.destination_available = true;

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
    return report;
} catch (...) {
    // The collector is best-effort and must never propagate allocation or
    // library exceptions into recovery startup.
    return {};
}
}  // namespace adamz::diagnostics
