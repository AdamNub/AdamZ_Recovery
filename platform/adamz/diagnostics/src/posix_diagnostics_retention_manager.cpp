#include "adamz/diagnostics/posix_diagnostics_retention_manager.h"

#include "adamz/diagnostics/rom_diagnostic_record.h"

#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <string>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

namespace adamz::diagnostics {
namespace {
constexpr char kEventLog[] = "boot-diagnostics.bin";
constexpr char kTempLog[] = ".diagnostics-retention.tmp";
constexpr char kEventMagic[] = {'A','Z','B','D'};
constexpr std::size_t kMaxArchiveRecords = 4096;
constexpr std::uint64_t kMaxPstoreRecordBytes = 512ULL * 1024ULL;

struct Fd {
    explicit Fd(int value = -1) : fd(value) {}
    ~Fd() { if (fd >= 0) close(fd); }
    Fd(const Fd&) = delete;
    Fd& operator=(const Fd&) = delete;
    int fd;
};

enum class Kind { kEvent, kPstore, kRom, kOther };
struct Item {
    Kind kind;
    std::string name;
    std::uint64_t timestamp_ms;
    std::uint64_t bytes;
    std::uint64_t offset{0};
    std::uint64_t length{0};
    dev_t device{0};
    ino_t inode{0};
    bool evict{false};
    bool in_rom_spool{false};
    bool protected_marker{false};
};
struct EventLog {
    std::vector<std::uint8_t> bytes;
    std::vector<Item> records;
    bool exists{false};
    dev_t device{0};
    ino_t inode{0};
};

std::uint32_t Get32(const std::uint8_t* p) {
    return static_cast<std::uint32_t>(p[0]) |
           (static_cast<std::uint32_t>(p[1]) << 8) |
           (static_cast<std::uint32_t>(p[2]) << 16) |
           (static_cast<std::uint32_t>(p[3]) << 24);
}
std::uint64_t Get64(const std::uint8_t* p) {
    std::uint64_t value = 0;
    for (unsigned i = 0; i < 8; ++i)
        value |= static_cast<std::uint64_t>(p[i]) << (i * 8);
    return value;
}
std::uint32_t Crc32(const std::uint8_t* p, std::size_t n) {
    std::uint32_t crc = 0xffffffffU;
    for (std::size_t i = 0; i < n; ++i) {
        crc ^= p[i];
        for (unsigned bit = 0; bit < 8; ++bit)
            crc = (crc >> 1) ^ ((crc & 1U) ? 0xedb88320U : 0U);
    }
    return ~crc;
}
bool ReadAll(int fd, std::vector<std::uint8_t>* bytes, std::uint64_t maximum,
             uid_t expected_owner_uid = geteuid()) {
    struct stat st{};
    if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) ||
        st.st_uid != expected_owner_uid || st.st_nlink != 1 ||
        (st.st_mode & 0077) != 0 || st.st_size < 0 ||
        static_cast<std::uint64_t>(st.st_size) > maximum) return false;
    bytes->resize(static_cast<std::size_t>(st.st_size));
    std::size_t offset = 0;
    while (offset < bytes->size()) {
        const ssize_t count = pread(fd, bytes->data() + offset,
                                    bytes->size() - offset,
                                    static_cast<off_t>(offset));
        if (count < 0 && errno == EINTR) continue;
        if (count <= 0) return false;
        offset += static_cast<std::size_t>(count);
    }
    return true;
}
bool ParseEventLog(int dirfd, EventLog* log, uid_t expected_owner_uid = geteuid()) {
    Fd file(openat(dirfd, kEventLog, O_RDONLY | O_CLOEXEC | O_NOFOLLOW));
    if (file.fd < 0) return errno == ENOENT;
    struct stat identity{};
    if (fstat(file.fd, &identity) != 0 ||
        !ReadAll(file.fd, &log->bytes, PosixDiagnosticsRetentionManager::kMaxArchiveBytes,
                 expected_owner_uid)) return false;
    log->exists = true;
    log->device = identity.st_dev;
    log->inode = identity.st_ino;
    std::uint64_t offset = 0;
    while (offset < log->bytes.size()) {
        const std::uint64_t remain = log->bytes.size() - offset;
        if (remain < 12) return false;
        const auto* frame = log->bytes.data() + offset;
        if (std::memcmp(frame, kEventMagic, sizeof(kEventMagic)) != 0) return false;
        const std::uint32_t payload = Get32(frame + 4);
        const std::uint64_t frame_size = 12ULL + payload;
        if (payload < 18 || payload > 1024 || frame_size > remain) return false;
        const std::uint32_t stored = Get32(frame + frame_size - 4);
        if (stored != Crc32(frame, static_cast<std::size_t>(frame_size - 4)))
            return false;
        const std::uint64_t timestamp_seconds = Get64(frame + 16);
        if (timestamp_seconds == 0 ||
            timestamp_seconds > UINT64_MAX / 1000ULL) return false;
        if (log->records.size() >= kMaxArchiveRecords) return false;
        log->records.push_back({Kind::kEvent, kEventLog,
            timestamp_seconds * 1000ULL, frame_size, offset, frame_size});
        offset += frame_size;
    }
    return true;
}
bool ParsePstoreTimestamp(const std::string& name, std::uint64_t* timestamp) {
    if (name.compare(0, 7, "pstore-") != 0 ||
        name.size() <= 12 || name.compare(name.size() - 4, 4, ".log") != 0)
        return false;
    const char* begin = name.c_str() + 7;
    const char* end_digits = std::strchr(begin, '-');
    if (end_digits == nullptr || end_digits == begin) return false;
    for (const char* p = begin; p != end_digits; ++p)
        if (*p < '0' || *p > '9') return false;
    const char* source = end_digits + 1;
    const char* source_end = name.c_str() + name.size() - 4;
    if (source >= source_end) return false;
    for (const char* p = source; p != source_end; ++p) {
        const char c = *p;
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.'))
            return false;
    }
    char* parsed_end = nullptr;
    errno = 0;
    const unsigned long long value = std::strtoull(begin, &parsed_end, 10);
    if (errno != 0 || parsed_end != end_digits || value == 0 ||
        value > UINT64_MAX / 1000ULL) return false;
    *timestamp = static_cast<std::uint64_t>(value) * 1000ULL;
    return true;
}
bool ScanFiles(int dirfd, uid_t expected_owner_uid,
               std::vector<Item>* items, std::uint64_t* total) {
    const int duplicate = openat(dirfd, ".", O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
    if (duplicate < 0) return false;
    DIR* stream = fdopendir(duplicate);
    if (stream == nullptr) { close(duplicate); return false; }
    bool ok = true;
    for (;;) {
        errno = 0;
        dirent* entry = readdir(stream);
        if (entry == nullptr) { if (errno != 0) ok = false; break; }
        const std::string name(entry->d_name);
        if (name == "." || name == ".." || name == kEventLog ||
            name == "boot-diagnostics.lock" || name == kTempLog ||
            name == ".adamz-rom-spool.lock" ||
            name.compare(0, 12, ".pstore-tmp-") == 0 ||
            name.compare(0, 16, ".rom-import-tmp-") == 0) continue;
        Kind kind;
        std::uint64_t timestamp = 0;
        const bool azdr_name = name.size() > 5 &&
            name.compare(name.size() - 5, 5, ".azdr") == 0;
        const bool pstore_name = name.compare(0, 7, "pstore-") == 0 &&
            name.size() >= 4 && name.compare(name.size() - 4, 4, ".log") == 0;
        bool protected_marker = false;
        if (azdr_name) {
            kind = Kind::kRom;
        } else if (pstore_name) {
            if (!ParsePstoreTimestamp(name, &timestamp)) { ok = false; break; }
            kind = Kind::kPstore;
        } else {
            // Unknown private files still consume the shared budget. Count them
            // as non-evictable so no writer can bypass the 4 MiB ceiling.
            kind = Kind::kOther;
            protected_marker = true;
        }
        struct stat st{};
        if (fstatat(dirfd, name.c_str(), &st, AT_SYMLINK_NOFOLLOW) != 0 ||
            !S_ISREG(st.st_mode) || st.st_uid != expected_owner_uid ||
            st.st_nlink != 1 || (st.st_mode & 0077) != 0 ||
            st.st_size <= 0) { ok = false; break; }
        if (kind == Kind::kPstore &&
            static_cast<std::uint64_t>(st.st_size) > kMaxPstoreRecordBytes) {
            ok = false;
            errno = EFBIG;
            break;
        }
        if (kind == Kind::kRom) {
            Fd file(openat(dirfd, name.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW));
            std::vector<std::uint8_t> encoded;
            RomDiagnosticRecord record;
            struct stat opened{};
            if (file.fd < 0 || fstat(file.fd, &opened) != 0 ||
                opened.st_dev != st.st_dev || opened.st_ino != st.st_ino ||
                !ReadAll(file.fd, &encoded, RomDiagnosticRecordCodec::kMaxEncodedBytes,
                         expected_owner_uid) ||
                !RomDiagnosticRecordCodec::Decode(encoded.data(), encoded.size(), &record) ||
                name != record.record_id + ".azdr") { ok = false; break; }
            timestamp = record.timestamp_unix_ms;
            protected_marker = record.type == RomDiagnosticRecordType::kBootStart ||
                record.type == RomDiagnosticRecordType::kBootComplete ||
                record.type == RomDiagnosticRecordType::kBootFailure;
        }
        if (items->size() >= kMaxArchiveRecords) { ok = false; errno = E2BIG; break; }
        const auto bytes = static_cast<std::uint64_t>(st.st_size);
        if (*total > UINT64_MAX - bytes) { ok = false; break; }
        *total += bytes;
        Item item{kind, name, timestamp, bytes, 0, 0, st.st_dev, st.st_ino};
        item.protected_marker = protected_marker;
        items->push_back(item);
    }
    closedir(stream);
    return ok;
}
bool ScanRomSpool(int dirfd, uid_t expected_owner_uid, std::vector<Item>* items, std::uint64_t* total) {
    // Open a new directory description: dup()/F_DUPFD_CLOEXEC shares the
    // directory stream offset with the caller, so later scans can start at EOF.
    const int duplicate = openat(dirfd, ".", O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
    if (duplicate < 0) return false;
    DIR* stream = fdopendir(duplicate);
    if (stream == nullptr) { close(duplicate); return false; }
    bool ok = true;
    for (;;) {
        errno = 0;
        dirent* entry = readdir(stream);
        if (entry == nullptr) { if (errno != 0) ok = false; break; }
        const std::string name(entry->d_name);
        if (name == "." || name == ".." || name == ".adamz-rom-spool.lock")
            continue;
        if (name.compare(0, 10, ".azdr-tmp-") == 0) {
            // A stale or unpublished spool temporary must be reconciled by
            // the spool before global retention; never count or delete it.
            ok = false; errno = EBUSY; break;
        }
        if (name.size() <= 5 || name.compare(name.size() - 5, 5, ".azdr") != 0) {
            // Unknown private files in the spool still consume physical budget.
            struct stat other{};
            if (fstatat(dirfd, name.c_str(), &other, AT_SYMLINK_NOFOLLOW) != 0 ||
                !S_ISREG(other.st_mode) || other.st_uid != expected_owner_uid ||
                other.st_nlink != 1 || (other.st_mode & 0077) != 0 ||
                other.st_size <= 0) { ok = false; errno = EPERM; break; }
            const auto bytes = static_cast<std::uint64_t>(other.st_size);
            if (items->size() >= kMaxArchiveRecords ||
                *total > UINT64_MAX - bytes) { ok = false; errno = E2BIG; break; }
            *total += bytes;
            items->push_back({Kind::kOther, name, 0, bytes,
                              0, 0, other.st_dev, other.st_ino, false, true, true});
            continue;
        }
        const std::string id = name.substr(0, name.size() - 5);
        struct stat st{};
        if (id.empty() || id.size() > 64 ||
            fstatat(dirfd, name.c_str(), &st, AT_SYMLINK_NOFOLLOW) != 0 ||
            !S_ISREG(st.st_mode) || st.st_uid != expected_owner_uid || st.st_nlink != 1 ||
            (st.st_mode & 0077) != 0 || st.st_size <= 0 ||
            static_cast<std::uint64_t>(st.st_size) >
                RomDiagnosticRecordCodec::kMaxEncodedBytes) {
            ok = false; errno = EPERM; break;
        }
        Fd file(openat(dirfd, name.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW));
        std::vector<std::uint8_t> encoded;
        RomDiagnosticRecord record;
        struct stat opened{};
        if (file.fd < 0 || fstat(file.fd, &opened) != 0 ||
            opened.st_dev != st.st_dev || opened.st_ino != st.st_ino ||
            !ReadAll(file.fd, &encoded, RomDiagnosticRecordCodec::kMaxEncodedBytes,
                     expected_owner_uid) ||
            !RomDiagnosticRecordCodec::Decode(encoded.data(), encoded.size(), &record) ||
            record.record_id != id) { ok = false; errno = EINVAL; break; }
        const auto bytes = static_cast<std::uint64_t>(st.st_size);
        if (items->size() >= kMaxArchiveRecords ||
            *total > UINT64_MAX - bytes) { ok = false; errno = E2BIG; break; }
        *total += bytes;
        const bool protected_marker =
            record.type == RomDiagnosticRecordType::kBootStart ||
            record.type == RomDiagnosticRecordType::kBootComplete ||
            record.type == RomDiagnosticRecordType::kBootFailure;
        items->push_back({Kind::kRom, name, record.timestamp_unix_ms, bytes,
                          0, 0, st.st_dev, st.st_ino, false, true, protected_marker});
    }
    closedir(stream);
    return ok;
}
bool WriteAll(int fd, const std::uint8_t* data, std::size_t size) {
    std::size_t offset = 0;
    while (offset < size) {
        const ssize_t count = write(fd, data + offset, size - offset);
        if (count < 0 && errno == EINTR) continue;
        if (count <= 0) return false;
        offset += static_cast<std::size_t>(count);
    }
    return true;
}
bool RemoveStaleRetentionTemp(int dirfd, uid_t expected_owner_uid = geteuid()) {
    struct stat st{};
    if (fstatat(dirfd, kTempLog, &st, AT_SYMLINK_NOFOLLOW) != 0)
        return errno == ENOENT;
    if (!S_ISREG(st.st_mode) || st.st_uid != expected_owner_uid ||
        st.st_nlink != 1 || (st.st_mode & 0077) != 0) return false;
    return unlinkat(dirfd, kTempLog, 0) == 0 && fsync(dirfd) == 0;
}
bool RewriteEventLog(int dirfd, const EventLog& log,
                     const std::vector<Item>& items,
                     uid_t expected_owner_uid = geteuid()) {
    if (!RemoveStaleRetentionTemp(dirfd)) return false;
    Fd output(openat(dirfd, kTempLog,
                     O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600));
    if (output.fd < 0) return false;
    bool ok = fchmod(output.fd, 0600) == 0;
    std::vector<const Item*> event_items;
    for (const auto& item : items)
        if (item.kind == Kind::kEvent && !item.evict) event_items.push_back(&item);
    std::sort(event_items.begin(), event_items.end(),
              [](const Item* a, const Item* b) { return a->offset < b->offset; });
    for (const Item* item : event_items) {
        const auto* frame = log.bytes.data() + item->offset;
        ok = ok && WriteAll(output.fd, frame, static_cast<std::size_t>(item->length));
        if (!ok) break;
    }
    if (ok) ok = fdatasync(output.fd) == 0;
    struct stat active{}, opened{}, temp_named{};
    if (ok) {
        const int named = fstatat(dirfd, kEventLog, &active, AT_SYMLINK_NOFOLLOW);
        if (log.exists) {
            ok = named == 0 && S_ISREG(active.st_mode) &&
                 active.st_uid == expected_owner_uid && active.st_nlink == 1 &&
                 active.st_dev == log.device && active.st_ino == log.inode;
        } else {
            ok = named != 0 && errno == ENOENT;
        }
    }
    if (ok) ok = fstat(output.fd, &opened) == 0 &&
                 S_ISREG(opened.st_mode) && opened.st_uid == expected_owner_uid &&
                 opened.st_nlink == 1 && (opened.st_mode & 0077) == 0 &&
                 fstatat(dirfd, kTempLog, &temp_named, AT_SYMLINK_NOFOLLOW) == 0 &&
                 temp_named.st_dev == opened.st_dev &&
                 temp_named.st_ino == opened.st_ino;
    if (ok) ok = renameat(dirfd, kTempLog, dirfd, kEventLog) == 0;
    if (ok) ok = fsync(dirfd) == 0;
    if (!ok) {
        // adamz-audit-allow: SA-SYS-001 reason=best-effort temp log cleanup after failed rotation
        (void)unlinkat(dirfd, kTempLog, 0);
        // adamz-audit-allow: SA-SYS-001 reason=best-effort dir sync after already-failed rotation
        (void)fsync(dirfd);
    }
    return ok;
}
bool RemoveFile(int dirfd, const Item& item, uid_t expected_owner_uid = geteuid()) {
    struct stat current{};
    if (fstatat(dirfd, item.name.c_str(), &current, AT_SYMLINK_NOFOLLOW) != 0 ||
        !S_ISREG(current.st_mode) || current.st_uid != expected_owner_uid ||
        current.st_nlink != 1 || (current.st_mode & 0077) != 0 ||
        current.st_dev != item.device || current.st_ino != item.inode ||
        unlinkat(dirfd, item.name.c_str(), 0) != 0) return false;
    return true;
}
}  // namespace

bool PosixDiagnosticsRetentionManager::MakeRoomLocked(
        int dirfd, std::uint64_t incoming_bytes, std::uint64_t max_bytes,
        uid_t expected_owner_uid) try {
    if (dirfd < 0 || max_bytes == 0 || max_bytes > kMaxArchiveBytes ||
        incoming_bytes > max_bytes ||
        !RemoveStaleRetentionTemp(dirfd, expected_owner_uid)) return false;
    EventLog log;
    if (!ParseEventLog(dirfd, &log, expected_owner_uid)) return false;
    std::vector<Item> items = log.records;
    std::uint64_t total = 0;
    for (const auto& item : items) {
        if (total > UINT64_MAX - item.bytes) return false;
        total += item.bytes;
    }
    if (!ScanFiles(dirfd, expected_owner_uid, &items, &total)) return false;
    std::sort(items.begin(), items.end(), [](const Item& a, const Item& b) {
        if (a.timestamp_ms != b.timestamp_ms) return a.timestamp_ms < b.timestamp_ms;
        if (a.kind != b.kind) return static_cast<int>(a.kind) < static_cast<int>(b.kind);
        if (a.name != b.name) return a.name < b.name;
        return a.offset < b.offset;
    });
    const std::uint64_t target_bytes = max_bytes - incoming_bytes;
    for (auto& item : items) {
        if (total <= target_bytes) break;
        if (item.protected_marker) continue;
        item.evict = true;
        total -= item.bytes;
    }
    if (total > target_bytes) return false;

    bool rewrite_events = false;
    for (const auto& item : items) {
        if (!item.evict) continue;
        if (item.kind == Kind::kEvent) {
            rewrite_events = true;
        } else if (!RemoveFile(dirfd, item, expected_owner_uid)) {
            return false;
        }
    }
    if (rewrite_events && !RewriteEventLog(dirfd, log, items, expected_owner_uid)) return false;
    return fsync(dirfd) == 0;
} catch (...) {
    return false;
}

bool PosixDiagnosticsRetentionManager::MakeRoomGlobalLocked(
        int archive_dirfd, int spool_dirfd, uid_t expected_spool_owner_uid,
        std::uint64_t incoming_bytes, const std::string& protected_spool_record_id,
        std::uint64_t max_bytes, uid_t expected_archive_owner_uid) try {
    if (archive_dirfd < 0 || spool_dirfd < 0 || max_bytes == 0 ||
        max_bytes > kMaxCombinedBytes || incoming_bytes > max_bytes ||
        !RemoveStaleRetentionTemp(archive_dirfd, expected_archive_owner_uid)) return false;
    struct stat archive_stat{}, spool_stat{};
    if (fstat(archive_dirfd, &archive_stat) != 0 ||
        fstat(spool_dirfd, &spool_stat) != 0 ||
        !S_ISDIR(archive_stat.st_mode) || !S_ISDIR(spool_stat.st_mode) ||
        archive_stat.st_uid != expected_archive_owner_uid ||
        spool_stat.st_uid != expected_spool_owner_uid ||
        (archive_stat.st_mode & 0077) != 0 || (spool_stat.st_mode & 0077) != 0 ||
        (archive_stat.st_dev == spool_stat.st_dev &&
         archive_stat.st_ino == spool_stat.st_ino)) return false;

    EventLog log;
    if (!ParseEventLog(archive_dirfd, &log, expected_archive_owner_uid)) return false;
    std::vector<Item> items = log.records;
    std::uint64_t total = 0;
    for (const auto& item : items) {
        if (total > UINT64_MAX - item.bytes) return false;
        total += item.bytes;
    }
    if (!ScanFiles(archive_dirfd, expected_archive_owner_uid, &items, &total) ||
        !ScanRomSpool(spool_dirfd, expected_spool_owner_uid, &items, &total)) return false;

    std::uint64_t archive_total = 0;
    std::uint64_t spool_total = 0;
    for (const auto& item : items) {
        std::uint64_t& pool_total = item.in_rom_spool ? spool_total : archive_total;
        if (pool_total > UINT64_MAX - item.bytes) return false;
        pool_total += item.bytes;
    }
    // The two physical pools each have a hard 2 MiB ceiling. Together they
    // provide the 4 MiB system budget even while Android cannot access the
    // recovery-owned archive. When both pools are mounted, this coordinator
    // additionally restores global oldest-first ordering. Existing pool
    // overages are recoverable by whole-record eviction below; reject only an
    // incoming archive record that can never fit in its pool.
    if (incoming_bytes > kMaxArchiveBytes) return false;
    std::sort(items.begin(), items.end(), [](const Item& a, const Item& b) {
        if (a.timestamp_ms != b.timestamp_ms) return a.timestamp_ms < b.timestamp_ms;
        if (a.kind != b.kind) return static_cast<int>(a.kind) < static_cast<int>(b.kind);
        if (a.name != b.name) return a.name < b.name;
        if (a.in_rom_spool != b.in_rom_spool) return a.in_rom_spool < b.in_rom_spool;
        return a.offset < b.offset;
    });
    const std::uint64_t target_bytes = max_bytes - incoming_bytes;
    const std::uint64_t target_archive_bytes = kMaxArchiveBytes - incoming_bytes;
    for (auto& item : items) {
        const bool global_over = total > target_bytes;
        const bool archive_over = archive_total > target_archive_bytes;
        const bool spool_over = spool_total > kMaxRomSpoolBytes;
        if (!global_over && !archive_over && !spool_over) break;
        // If only one physical pool exceeds its own quota, do not evict
        // records from the other pool: such deletions cannot fix the violated
        // constraint. If the combined budget is exceeded, choose globally
        // oldest complete records regardless of pool.
        const bool helps = global_over ||
            (item.in_rom_spool ? spool_over : archive_over);
        if (!helps || item.protected_marker ||
            (item.in_rom_spool && !protected_spool_record_id.empty() &&
             item.name == protected_spool_record_id + ".azdr")) continue;
        item.evict = true;
        total -= item.bytes;
        if (item.in_rom_spool) spool_total -= item.bytes;
        else archive_total -= item.bytes;
    }
    if (total > target_bytes || archive_total > target_archive_bytes ||
        spool_total > kMaxRomSpoolBytes) return false;

    bool rewrite_events = false;
    for (const auto& item : items) {
        if (!item.evict) continue;
        if (item.kind == Kind::kEvent) {
            rewrite_events = true;
            continue;
        }
        const int target = item.in_rom_spool ? spool_dirfd : archive_dirfd;
        if (!RemoveFile(target, item, item.in_rom_spool
                                          ? expected_spool_owner_uid
                                          : expected_archive_owner_uid)) return false;
    }
    if (rewrite_events &&
        !RewriteEventLog(archive_dirfd, log, items, expected_archive_owner_uid)) return false;
    return fsync(archive_dirfd) == 0 && fsync(spool_dirfd) == 0;
} catch (...) {
    return false;
}

bool PosixDiagnosticsRetentionManager::EnforceGlobalLocked(
        int archive_dirfd, int spool_dirfd, uid_t expected_spool_owner_uid,
        std::uint64_t max_bytes, uid_t expected_archive_owner_uid) {
    return MakeRoomGlobalLocked(archive_dirfd, spool_dirfd, expected_spool_owner_uid,
                                0, {}, max_bytes, expected_archive_owner_uid);
}

bool PosixDiagnosticsRetentionManager::EnforceGlobal(
        const std::string& archive_path, const std::string& spool_path,
        uid_t expected_spool_owner_uid, uid_t expected_archive_owner_uid) try {
    if (archive_path.empty() || spool_path.empty()) return false;
    Fd archive(open(archive_path.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW));
    Fd spool(open(spool_path.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW));
    if (archive.fd < 0 || spool.fd < 0) return false;
    struct stat archive_stat{}, spool_stat{};
    if (fstat(archive.fd, &archive_stat) != 0 || fstat(spool.fd, &spool_stat) != 0 ||
        !S_ISDIR(archive_stat.st_mode) || !S_ISDIR(spool_stat.st_mode) ||
        archive_stat.st_uid != expected_archive_owner_uid ||
        spool_stat.st_uid != expected_spool_owner_uid ||
        (archive_stat.st_mode & 0077) != 0 || (spool_stat.st_mode & 0077) != 0) return false;
    Fd spool_lock(openat(spool.fd, ".adamz-rom-spool.lock", O_RDWR | O_CLOEXEC | O_NOFOLLOW));
    Fd archive_lock(openat(archive.fd, "boot-diagnostics.lock", O_RDWR | O_CLOEXEC | O_NOFOLLOW));
    struct stat spool_lock_stat{}, archive_lock_stat{};
    if (spool_lock.fd < 0 || archive_lock.fd < 0 ||
        fstat(spool_lock.fd, &spool_lock_stat) != 0 || fstat(archive_lock.fd, &archive_lock_stat) != 0 ||
        !S_ISREG(spool_lock_stat.st_mode) || spool_lock_stat.st_uid != expected_spool_owner_uid ||
        spool_lock_stat.st_nlink != 1 || (spool_lock_stat.st_mode & 0077) != 0 ||
        !S_ISREG(archive_lock_stat.st_mode) || archive_lock_stat.st_uid != expected_archive_owner_uid ||
        archive_lock_stat.st_nlink != 1 || (archive_lock_stat.st_mode & 0077) != 0 ||
        flock(spool_lock.fd, LOCK_EX) != 0) return false;
    if (flock(archive_lock.fd, LOCK_EX) != 0) {
        (void)flock(spool_lock.fd, LOCK_UN); return false;
    }
    const bool ok = EnforceGlobalLocked(archive.fd, spool.fd,
                                        expected_spool_owner_uid,
                                        kMaxCombinedBytes,
                                        expected_archive_owner_uid);
    (void)flock(archive_lock.fd, LOCK_UN);
    (void)flock(spool_lock.fd, LOCK_UN);
    return ok;
} catch (...) { return false; }

}  // namespace adamz::diagnostics
