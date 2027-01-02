#include "adamz/diagnostics/posix_rom_diagnostic_importer.h"

#include <algorithm>
#include <cerrno>
#include <dirent.h>
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#include <utility>
#include <vector>

namespace adamz::diagnostics {
namespace {
constexpr char kLockName[] = ".adamz-rom-spool.lock";
constexpr char kSuffix[] = ".azdr";
constexpr std::size_t kMaxName = 64;

struct Fd {
    explicit Fd(int value = -1) : fd(value) {}
    ~Fd() { if (fd >= 0) close(fd); }
    Fd(const Fd&) = delete;
    Fd& operator=(const Fd&) = delete;
    int fd;
};

bool SafeId(const std::string& id) {
    if (id.empty() || id.size() > kMaxName || id == "." || id == "..") return false;
    for (unsigned char c : id) {
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.')) return false;
    }
    return true;
}

bool ReadRecordAt(int dirfd, const std::string& name, uid_t expected_owner_uid,
                  RomDiagnosticRecord* record, std::uint64_t* bytes_read, struct stat* identity) {
    Fd file(openat(dirfd, name.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW));
    if (file.fd < 0 || record == nullptr || bytes_read == nullptr) return false;
    struct stat st{};
    if (fstat(file.fd, &st) != 0 || !S_ISREG(st.st_mode) ||
        st.st_uid != expected_owner_uid || st.st_nlink != 1 || (st.st_mode & 0077) != 0 ||
        st.st_size <= 0 ||
        static_cast<std::uint64_t>(st.st_size) > RomDiagnosticRecordCodec::kMaxEncodedBytes)
        return false;
    std::vector<std::uint8_t> encoded(static_cast<std::size_t>(st.st_size));
    std::size_t offset = 0;
    while (offset < encoded.size()) {
        const ssize_t count = pread(file.fd, encoded.data() + offset,
                                    encoded.size() - offset, static_cast<off_t>(offset));
        if (count < 0 && errno == EINTR) continue;
        if (count <= 0) return false;
        offset += static_cast<std::size_t>(count);
    }
    if (!RomDiagnosticRecordCodec::Decode(encoded.data(), encoded.size(), record)) return false;
    const std::string id = name.substr(0, name.size() - (sizeof(kSuffix) - 1));
    if (!SafeId(id) || record->record_id != id) return false;
    *bytes_read = encoded.size();
    if (identity != nullptr) *identity = st;
    return true;
}

int OpenLock(int dirfd, uid_t expected_owner_uid) {
    const int fd = openat(dirfd, kLockName,
                          O_RDWR | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0) return -1;
    struct stat st{};
    if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) ||
        st.st_uid != expected_owner_uid || st.st_nlink != 1 || (st.st_mode & 0077) != 0) {
        close(fd);
        errno = EPERM;
        return -1;
    }
    return fd;
}
}  // namespace

PosixRomDiagnosticImporter::PosixRomDiagnosticImporter(
        std::string directory_path, uid_t expected_owner_uid,
        IRomDiagnosticImportSink& sink)
    : directory_path_(std::move(directory_path)),
      expected_owner_uid_(expected_owner_uid), sink_(sink) {}

bool PosixRomDiagnosticImporter::ImportAvailable(
        RomDiagnosticImportResult* result) try {
    if (result == nullptr) return false;
    *result = {};
    if (directory_path_.empty()) return false;

    Fd directory(open(directory_path_.c_str(),
                      O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW));
    if (directory.fd < 0) return false;
    struct stat directory_stat{};
    if (fstat(directory.fd, &directory_stat) != 0 ||
        !S_ISDIR(directory_stat.st_mode) || directory_stat.st_uid != expected_owner_uid_ ||
        (directory_stat.st_mode & 0077) != 0) return false;

    Fd lock(OpenLock(directory.fd, expected_owner_uid_));
    if (lock.fd < 0 || flock(lock.fd, LOCK_EX) != 0) return false;

    const int duplicate = dup(directory.fd);
    if (duplicate < 0) {
        (void)flock(lock.fd, LOCK_UN);
        return false;
    }
    DIR* stream = fdopendir(duplicate);
    if (stream == nullptr) {
        close(duplicate);
        (void)flock(lock.fd, LOCK_UN);
        return false;
    }

    std::vector<std::string> names;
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
        const std::string id = name.substr(0, name.size() - (sizeof(kSuffix) - 1));
        if (!SafeId(id)) { ok = false; errno = EPERM; break; }
        names.push_back(name);
        if (names.size() > kMaxSourceRecords) { ok = false; errno = E2BIG; break; }
    }
    closedir(stream);
    struct PendingRecord {
        std::string name;
        RomDiagnosticRecord record;
        struct stat source_identity{};
        std::uint64_t bytes{0};
    };
    std::vector<PendingRecord> pending;
    std::uint64_t total_bytes = 0;
    if (ok) {
        pending.reserve(names.size());
        for (const auto& name : names) {
            PendingRecord item;
            item.name = name;
            if (!ReadRecordAt(directory.fd, name, expected_owner_uid_, &item.record,
                              &item.bytes, &item.source_identity) ||
                item.bytes > kMaxSourceBytes ||
                total_bytes > kMaxSourceBytes - item.bytes) {
                ok = false;
                break;
            }
            total_bytes += item.bytes;
            pending.push_back(std::move(item));
        }
    }

    // Import in record chronology, not filename/lexicographic order. The
    // per-session sequence is the deterministic tie-breaker when wall-clock
    // timestamps are equal or unavailable.
    std::sort(pending.begin(), pending.end(),
              [](const PendingRecord& a, const PendingRecord& b) {
        if (a.record.timestamp_unix_ms != b.record.timestamp_unix_ms)
            return a.record.timestamp_unix_ms < b.record.timestamp_unix_ms;
        if (a.record.boot_session_id != b.record.boot_session_id)
            return a.record.boot_session_id < b.record.boot_session_id;
        if (a.record.sequence != b.record.sequence)
            return a.record.sequence < b.record.sequence;
        return a.record.record_id < b.record.record_id;
    });

    if (ok) for (const auto& item : pending) {
        bool committed = false;
        try {
            committed = sink_.Commit(item.record);
        } catch (...) {
            committed = false;
        }
        if (!committed) {
            ok = false;
            break;
        }

        // The sink contract makes retry after a crash between Commit and
        // unlink safe: the same record_id is committed idempotently.
        struct stat current_identity{};
        if (fstatat(directory.fd, item.name.c_str(), &current_identity,
                    AT_SYMLINK_NOFOLLOW) != 0 ||
            !S_ISREG(current_identity.st_mode) ||
            current_identity.st_uid != expected_owner_uid_ ||
            current_identity.st_nlink != 1 || (current_identity.st_mode & 0077) != 0 ||
            current_identity.st_dev != item.source_identity.st_dev ||
            current_identity.st_ino != item.source_identity.st_ino ||
            unlinkat(directory.fd, item.name.c_str(), 0) != 0 ||
            fsync(directory.fd) != 0) {
            ok = false;
            break;
        }
        ++result->imported;
    }

    if (ok) {
        // Count source records left behind only after a complete successful pass.
        result->remaining = 0;
    } else {
        result->remaining = pending.size() - result->imported;
    }
    (void)flock(lock.fd, LOCK_UN);
    return ok;
} catch (...) {
    if (result != nullptr) *result = {};
    return false;
}

}  // namespace adamz::diagnostics
