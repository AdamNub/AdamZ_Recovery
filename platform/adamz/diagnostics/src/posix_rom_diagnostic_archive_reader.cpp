#include "adamz/diagnostics/posix_rom_diagnostic_archive_reader.h"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <dirent.h>
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#include <utility>

namespace adamz::diagnostics {
namespace {
constexpr char kLock[] = "boot-diagnostics.lock";
constexpr char kSuffix[] = ".azdr";

struct Fd {
    explicit Fd(int value = -1) : fd(value) {}
    ~Fd() { if (fd >= 0) close(fd); }
    Fd(const Fd&) = delete;
    Fd& operator=(const Fd&) = delete;
    int fd;
};

bool SafeArchiveDirectory(int fd) {
    struct stat st{};
    return fstat(fd, &st) == 0 && S_ISDIR(st.st_mode) &&
           st.st_uid == geteuid() && (st.st_mode & 0077) == 0;
}

bool ReadRecord(int dirfd, const std::string& name,
                RomDiagnosticRecord* record, std::uint64_t* size) {
    Fd file(openat(dirfd, name.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW));
    if (file.fd < 0) return false;
    struct stat st{};
    if (fstat(file.fd, &st) != 0 || !S_ISREG(st.st_mode) ||
        st.st_uid != geteuid() || st.st_nlink != 1 ||
        (st.st_mode & 0077) != 0 || st.st_size <= 0 ||
        static_cast<std::uint64_t>(st.st_size) >
            RomDiagnosticRecordCodec::kMaxEncodedBytes) return false;
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(st.st_size));
    std::size_t offset = 0;
    while (offset < bytes.size()) {
        const ssize_t count = pread(file.fd, bytes.data() + offset,
                                    bytes.size() - offset,
                                    static_cast<off_t>(offset));
        if (count < 0 && errno == EINTR) continue;
        if (count <= 0) return false;
        offset += static_cast<std::size_t>(count);
    }
    if (!RomDiagnosticRecordCodec::Decode(bytes.data(), bytes.size(), record) ||
        name != record->record_id + kSuffix) return false;
    *size = static_cast<std::uint64_t>(st.st_size);
    return true;
}

bool ContainsInsensitive(const std::string& value, const std::string& needle) {
    if (needle.empty()) return true;
    if (needle.size() > value.size()) return false;
    return std::search(value.begin(), value.end(), needle.begin(), needle.end(),
        [](unsigned char a, unsigned char b) {
            return std::tolower(a) == std::tolower(b);
        }) != value.end();
}

bool Matches(const RomDiagnosticRecord& record,
             const RomDiagnosticArchiveQuery& query) {
    if (!query.rom_install_id.empty() &&
        record.rom_install_id != query.rom_install_id) return false;
    if (!query.boot_session_id.empty() &&
        record.boot_session_id != query.boot_session_id) return false;
    if (!query.rom_fingerprint.empty() &&
        record.rom_fingerprint != query.rom_fingerprint) return false;
    if (!query.source.empty() && record.source != query.source) return false;
    if (query.filter_type && record.type != query.type) return false;
    if (query.after_timestamp_unix_ms != 0 &&
        record.timestamp_unix_ms < query.after_timestamp_unix_ms) return false;
    if (query.before_timestamp_unix_ms != 0 &&
        record.timestamp_unix_ms > query.before_timestamp_unix_ms) return false;
    if (query.text.empty()) return true;
    if (ContainsInsensitive(record.record_id, query.text) ||
        ContainsInsensitive(record.rom_install_id, query.text) ||
        ContainsInsensitive(record.rom_fingerprint, query.text) ||
        ContainsInsensitive(record.boot_session_id, query.text) ||
        ContainsInsensitive(record.source, query.text)) return true;
    const std::string payload(record.payload.begin(), record.payload.end());
    return ContainsInsensitive(payload, query.text);
}
}  // namespace

PosixRomDiagnosticArchiveReader::PosixRomDiagnosticArchiveReader(
        std::string archive_directory)
    : archive_directory_(std::move(archive_directory)) {}

bool PosixRomDiagnosticArchiveReader::Query(
        const RomDiagnosticArchiveQuery& query,
        std::vector<RomDiagnosticRecord>* records) const try {
    if (records == nullptr) return false;
    records->clear();
    if (archive_directory_.empty() ||
        (query.after_timestamp_unix_ms != 0 &&
         query.before_timestamp_unix_ms != 0 &&
         query.after_timestamp_unix_ms > query.before_timestamp_unix_ms))
        return false;

    Fd directory(open(archive_directory_.c_str(),
                      O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW));
    if (directory.fd < 0 || !SafeArchiveDirectory(directory.fd)) return false;
    Fd lock(openat(directory.fd, kLock, O_RDONLY | O_CLOEXEC | O_NOFOLLOW));
    struct stat lock_stat{};
    if (lock.fd < 0 || fstat(lock.fd, &lock_stat) != 0 ||
        !S_ISREG(lock_stat.st_mode) || lock_stat.st_uid != geteuid() ||
        lock_stat.st_nlink != 1 || (lock_stat.st_mode & 0077) != 0 ||
        flock(lock.fd, LOCK_SH) != 0) return false;

    const int duplicate = fcntl(directory.fd, F_DUPFD_CLOEXEC, 0);
    if (duplicate < 0) { (void)flock(lock.fd, LOCK_UN); return false; }
    DIR* stream = fdopendir(duplicate);
    if (stream == nullptr) {
        close(duplicate);
        (void)flock(lock.fd, LOCK_UN);
        return false;
    }

    std::vector<RomDiagnosticRecord> found;
    std::uint64_t total_bytes = 0;
    bool ok = true;
    for (;;) {
        errno = 0;
        dirent* entry = readdir(stream);
        if (entry == nullptr) {
            if (errno != 0) ok = false;
            break;
        }
        const std::string name(entry->d_name);
        if (name.size() <= sizeof(kSuffix) - 1 ||
            name.compare(name.size() - (sizeof(kSuffix) - 1),
                         sizeof(kSuffix) - 1, kSuffix) != 0) continue;
        RomDiagnosticRecord record;
        std::uint64_t bytes = 0;
        if (!ReadRecord(directory.fd, name, &record, &bytes) ||
            total_bytes > kMaxArchiveBytes - bytes ||
            found.size() >= kMaxRecords) {
            ok = false;
            break;
        }
        total_bytes += bytes;
        if (Matches(record, query)) found.push_back(std::move(record));
    }
    closedir(stream);
    (void)flock(lock.fd, LOCK_UN);
    if (!ok) return false;

    std::stable_sort(found.begin(), found.end(),
        [](const RomDiagnosticRecord& a, const RomDiagnosticRecord& b) {
            if (a.timestamp_unix_ms != b.timestamp_unix_ms)
                return a.timestamp_unix_ms < b.timestamp_unix_ms;
            if (a.boot_session_id != b.boot_session_id)
                return a.boot_session_id < b.boot_session_id;
            return a.sequence < b.sequence;
        });
    if (query.limit != 0 && found.size() > query.limit)
        found.resize(query.limit);
    *records = std::move(found);
    return true;
} catch (...) {
    if (records != nullptr) records->clear();
    return false;
}

}  // namespace adamz::diagnostics
