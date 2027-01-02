#include "adamz/diagnostics/posix_rom_diagnostic_spool.h"
#include "adamz/diagnostics/posix_diagnostics_retention_manager.h"

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <cstdint>
#include <dirent.h>
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#include <utility>

namespace adamz::diagnostics {
namespace {
constexpr char kLockName[] = ".adamz-rom-spool.lock";
constexpr char kTempPrefix[] = ".azdr-tmp-";
constexpr char kRecordSuffix[] = ".azdr";
constexpr std::size_t kMaxRecords = 4096;
constexpr std::size_t kMaxScannedRecords = 40000;
constexpr std::uint64_t kAbsoluteMaxBytes = 2ULL * 1024ULL * 1024ULL;

struct StoredRecord { std::string filename; RomDiagnosticRecord record; std::uint64_t bytes; bool protected_marker{false}; };

struct Fd {
    explicit Fd(int fd = -1) : value(fd) {}
    ~Fd() { if (value >= 0) close(value); }
    Fd(const Fd&) = delete;
    Fd& operator=(const Fd&) = delete;
    int value;
};

bool SafeId(const std::string& value) {
    if (value.empty() || value.size() > 64) return false;
    for (unsigned char c : value) {
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.'))
            return false;
    }
    return value != "." && value != "..";
}

bool WriteAll(int fd, const std::uint8_t* data, std::size_t size) {
    std::size_t done = 0;
    while (done < size) {
        const ssize_t count = write(fd, data + done, size - done);
        if (count < 0 && errno == EINTR) continue;
        if (count <= 0) { if (count == 0) errno = EIO; return false; }
        done += static_cast<std::size_t>(count);
    }
    return true;
}

bool ReadAll(int fd, std::vector<std::uint8_t>* data) {
    if (data == nullptr) return false;
    data->clear();
    struct stat st{};
    if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) ||
        st.st_uid != geteuid() || st.st_nlink != 1 ||
        (st.st_mode & 0077) != 0 || st.st_size < 0 ||
        static_cast<std::uint64_t>(st.st_size) > RomDiagnosticRecordCodec::kMaxEncodedBytes)
        return false;
    data->resize(static_cast<std::size_t>(st.st_size));
    std::size_t done = 0;
    while (done < data->size()) {
        const ssize_t count = pread(fd, data->data() + done, data->size() - done,
                                    static_cast<off_t>(done));
        if (count < 0 && errno == EINTR) continue;
        if (count <= 0) { data->clear(); return false; }
        done += static_cast<std::size_t>(count);
    }
    return true;
}

bool PrivateDirectory(int fd) {
    struct stat st{};
    return fstat(fd, &st) == 0 && S_ISDIR(st.st_mode) &&
           st.st_uid == geteuid() && (st.st_mode & 0077) == 0;
}

int OpenLock(int dirfd) {
    const int fd = openat(dirfd, kLockName,
                          O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (fd < 0) return -1;
    struct stat st{};
    if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) ||
        st.st_uid != geteuid() || st.st_nlink != 1 || (st.st_mode & 0077) != 0) {
        close(fd); errno = EPERM; return -1;
    }
    return fd;
}

bool ReadExisting(int dirfd, const std::string& filename,
                  std::vector<std::uint8_t>* bytes);

bool RemoveAbandonedTemps(int dirfd) {
    const int duplicate = openat(dirfd, ".", O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
    if (duplicate < 0) return false;
    DIR* directory = fdopendir(duplicate);
    if (directory == nullptr) { close(duplicate); return false; }
    bool ok = true;
    for (;;) {
        errno = 0;
        dirent* entry = readdir(directory);
        if (entry == nullptr) {
            if (errno != 0) ok = false;
            break;
        }
        const std::string name(entry->d_name);
        if (name.compare(0, sizeof(kTempPrefix) - 1, kTempPrefix) != 0) continue;
        const std::string id = name.substr(sizeof(kTempPrefix) - 1);
        if (!SafeId(id)) { errno = EPERM; ok = false; break; }
        struct stat temp_st{};
        if (fstatat(dirfd, name.c_str(), &temp_st, AT_SYMLINK_NOFOLLOW) != 0) {
            if (errno == ENOENT) continue;
            ok = false; break;
        }
        if (!S_ISREG(temp_st.st_mode) || temp_st.st_uid != geteuid() ||
            (temp_st.st_mode & 0077) != 0 ||
            (temp_st.st_nlink != 1 && temp_st.st_nlink != 2)) {
            errno = EPERM; ok = false; break;
        }
        const std::string final_name = id + kRecordSuffix;
        if (temp_st.st_nlink == 2) {
            // Crash after linkat(publication) but before unlinkat(temp):
            // accept only when both names identify the same owned inode.
            struct stat final_st{};
            if (fstatat(dirfd, final_name.c_str(), &final_st, AT_SYMLINK_NOFOLLOW) != 0 ||
                !S_ISREG(final_st.st_mode) || final_st.st_uid != geteuid() ||
                final_st.st_nlink != 2 || (final_st.st_mode & 0077) != 0 ||
                final_st.st_dev != temp_st.st_dev || final_st.st_ino != temp_st.st_ino) {
                errno = EPERM; ok = false; break;
            }
            if (unlinkat(dirfd, name.c_str(), 0) != 0) { ok = false; break; }
            continue;
        }

        // A fully written, checksummed temporary record may have survived a
        // crash before publication. Recover it rather than discarding evidence.
        std::vector<std::uint8_t> bytes;
        if (!ReadExisting(dirfd, name, &bytes)) { ok = false; break; }
        RomDiagnosticRecord record;
        if (!RomDiagnosticRecordCodec::Decode(bytes.data(), bytes.size(), &record)) {
            // Incomplete/uncommitted temp: discard the entire temp file.
            if (unlinkat(dirfd, name.c_str(), 0) != 0) { ok = false; break; }
            continue;
        }
        if (record.record_id != id) { errno = EINVAL; ok = false; break; }

        struct stat final_st{};
        if (fstatat(dirfd, final_name.c_str(), &final_st, AT_SYMLINK_NOFOLLOW) == 0) {
            std::vector<std::uint8_t> existing;
            if (!ReadExisting(dirfd, final_name, &existing) || existing != bytes) {
                errno = EEXIST; ok = false; break;
            }
        } else if (errno == ENOENT) {
            if (linkat(dirfd, name.c_str(), dirfd, final_name.c_str(), 0) != 0) {
                if (errno != EEXIST) { ok = false; break; }
                std::vector<std::uint8_t> existing;
                if (!ReadExisting(dirfd, final_name, &existing) || existing != bytes) {
                    errno = EEXIST; ok = false; break;
                }
            }
        } else {
            ok = false; break;
        }
        if (unlinkat(dirfd, name.c_str(), 0) != 0) { ok = false; break; }
    }
    closedir(directory);
    if (ok) ok = fsync(dirfd) == 0;
    return ok;
}

bool ReadExisting(int dirfd, const std::string& filename,
                  std::vector<std::uint8_t>* bytes) {
    Fd existing(openat(dirfd, filename.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW));
    if (existing.value < 0) return false;
    return ReadAll(existing.value, bytes);
}


bool ScanRecords(int dirfd, std::vector<StoredRecord>* stored, std::uint64_t* total) {
    if (!stored || !total) return false;
    stored->clear(); *total = 0;
    int copy = openat(dirfd, ".", O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW); if (copy < 0) return false;
    DIR* d = fdopendir(copy); if (!d) { close(copy); return false; }
    bool ok = true;
    for (;;) {
        errno = 0; dirent* e = readdir(d);
        if (!e) { if (errno) ok = false; break; }
        std::string name(e->d_name);
        if (name.size() <= sizeof(kRecordSuffix)-1 ||
            name.compare(name.size()-(sizeof(kRecordSuffix)-1), sizeof(kRecordSuffix)-1, kRecordSuffix) != 0) continue;
        std::string id = name.substr(0, name.size()-(sizeof(kRecordSuffix)-1));
        struct stat st{};
        if (!SafeId(id) || fstatat(dirfd,name.c_str(),&st,AT_SYMLINK_NOFOLLOW)!=0 ||
            !S_ISREG(st.st_mode) || st.st_uid!=geteuid() || st.st_nlink!=1 ||
            (st.st_mode&0077)!=0 || st.st_size<0 ||
            static_cast<std::uint64_t>(st.st_size)>RomDiagnosticRecordCodec::kMaxEncodedBytes) {
            ok=false; errno=EPERM; break;
        }
        std::vector<std::uint8_t> bytes;
        if (!ReadExisting(dirfd,name,&bytes)) { ok=false; break; }
        RomDiagnosticRecord rec;
        if (!RomDiagnosticRecordCodec::Decode(bytes.data(),bytes.size(),&rec) || rec.record_id!=id) {
            ok=false; errno=EINVAL; break;
        }
        if (*total > UINT64_MAX-bytes.size()) { ok=false; errno=EOVERFLOW; break; }
        *total += bytes.size();
        const bool protected_marker = rec.type == RomDiagnosticRecordType::kBootStart ||
            rec.type == RomDiagnosticRecordType::kBootComplete ||
            rec.type == RomDiagnosticRecordType::kBootFailure;
        stored->push_back({name,std::move(rec),static_cast<std::uint64_t>(bytes.size()),protected_marker});
        if (stored->size()>kMaxScannedRecords) { ok=false; errno=E2BIG; break; }
    }
    closedir(d);
    if (!ok) { stored->clear(); *total=0; }
    return ok;
}
bool EnforceBudget(int dirfd, std::uint64_t limit, std::uint64_t incoming_bytes = 0,
                   std::size_t incoming_records = 0,
                   const std::string& shared_archive_path = {},
                   uid_t expected_archive_owner_uid = 0,
                   const std::string& protected_record_id = {}) {
    if (incoming_bytes > limit || incoming_records > kMaxRecords) return false;
    if (!shared_archive_path.empty()) {
        // Caller already holds the ROM spool lock; acquire the archive lock
        // second so the spool -> archive lock order is preserved.
        Fd archive(open(shared_archive_path.c_str(),
                        O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW));
        if (archive.value >= 0) {
            Fd archive_lock(openat(archive.value, "boot-diagnostics.lock",
                                   O_RDWR | O_CLOEXEC | O_NOFOLLOW));
            struct stat lock_stat{};
            if (archive_lock.value < 0 ||
                fstat(archive_lock.value, &lock_stat) != 0 ||
                !S_ISREG(lock_stat.st_mode) ||
                lock_stat.st_uid != expected_archive_owner_uid ||
                lock_stat.st_nlink != 1 || (lock_stat.st_mode & 0077) != 0 ||
                flock(archive_lock.value, LOCK_EX) != 0) return false;
            const bool ok = PosixDiagnosticsRetentionManager::MakeRoomGlobalLocked(
                archive.value, dirfd, geteuid(), incoming_bytes, protected_record_id,
                PosixDiagnosticsRetentionManager::kMaxCombinedBytes,
                expected_archive_owner_uid);
            (void)flock(archive_lock.value, LOCK_UN);
            return ok;
        }
        if (errno != ENOENT) return false;
        // The recovery archive is not mounted; the local 2 MiB spool bound
        // still preserves the physical 4 MiB combined ceiling.
    }
    std::vector<StoredRecord> items; std::uint64_t total=0;
    if (!ScanRecords(dirfd,&items,&total)) return false;
    std::sort(items.begin(),items.end(),[](const StoredRecord& a,const StoredRecord& b) {
        if (a.record.timestamp_unix_ms!=b.record.timestamp_unix_ms)
            return a.record.timestamp_unix_ms<b.record.timestamp_unix_ms;
        if (a.record.monotonic_elapsed_ms!=b.record.monotonic_elapsed_ms)
            return a.record.monotonic_elapsed_ms<b.record.monotonic_elapsed_ms;
        if (a.record.sequence!=b.record.sequence) return a.record.sequence<b.record.sequence;
        return a.record.record_id<b.record.record_id;
    });
    const std::uint64_t target_bytes = limit - incoming_bytes;
    const std::size_t target_records = kMaxRecords - incoming_records;
    bool changed=false; std::size_t count=items.size();
    for (const auto& item:items) {
        if (total<=target_bytes && count<=target_records) break;
        if (item.protected_marker) continue;
        if (unlinkat(dirfd,item.filename.c_str(),0)!=0) return false;
        total-=item.bytes; --count; changed=true;
    }
    if (total > target_bytes || count > target_records) return false;
    return !changed || fsync(dirfd)==0;
}

bool AppendLocked(int dirfd, const RomDiagnosticRecord& record,
                  const std::vector<std::uint8_t>& encoded) {
    const std::string final_name = record.record_id + kRecordSuffix;
    const std::string temp_name = std::string(kTempPrefix) + record.record_id;
    struct stat final_stat{};
    if (fstatat(dirfd, final_name.c_str(), &final_stat, AT_SYMLINK_NOFOLLOW) == 0) {
        std::vector<std::uint8_t> existing;
        return ReadExisting(dirfd, final_name, &existing) && existing == encoded;
    }
    if (errno != ENOENT) return false;

    struct stat temp_stat{};
    if (fstatat(dirfd, temp_name.c_str(), &temp_stat, AT_SYMLINK_NOFOLLOW) == 0) {
        if (!S_ISREG(temp_stat.st_mode) || temp_stat.st_uid != geteuid() ||
            temp_stat.st_nlink != 1 || (temp_stat.st_mode & 0077) != 0) {
            errno = EPERM; return false;
        }
        if (unlinkat(dirfd, temp_name.c_str(), 0) != 0) return false;
    } else if (errno != ENOENT) {
        return false;
    }

    Fd temp(openat(dirfd, temp_name.c_str(),
                   O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600));
    if (temp.value < 0) return false;
    bool ok = fchmod(temp.value, 0600) == 0 &&
              WriteAll(temp.value, encoded.data(), encoded.size()) &&
              fdatasync(temp.value) == 0;
    struct stat st{};
    if (ok) ok = fstat(temp.value, &st) == 0 && S_ISREG(st.st_mode) &&
                 st.st_uid == geteuid() && st.st_nlink == 1 &&
                 (st.st_mode & 0077) == 0 &&
                 static_cast<std::size_t>(st.st_size) == encoded.size();
    // linkat publishes atomically without replacing a pre-existing record.
    if (ok) ok = linkat(dirfd, temp_name.c_str(), dirfd, final_name.c_str(), 0) == 0;
    if (ok) ok = unlinkat(dirfd, temp_name.c_str(), 0) == 0;
    if (ok) ok = fsync(dirfd) == 0;
    if (!ok) {
        // If publication already happened, preserve the complete final record.
        // A later Initialize removes only the validated temporary link.
        // adamz-audit-allow: SA-SYS-001 reason=best-effort temp link cleanup after failed publish
        (void)unlinkat(dirfd, temp_name.c_str(), 0);
        // adamz-audit-allow: SA-SYS-001 reason=best-effort dir sync after already-failed publish
        (void)fsync(dirfd);
    }
    return ok;
}
}  // namespace

PosixRomDiagnosticSpool::PosixRomDiagnosticSpool(std::string path, std::uint64_t max_bytes)
    : directory_path_(std::move(path)), max_bytes_(max_bytes==0 || max_bytes>kAbsoluteMaxBytes ? kAbsoluteMaxBytes : max_bytes) {}

bool PosixRomDiagnosticSpool::ConfigureSharedRetention(
        std::string archive_directory_path, uid_t expected_archive_owner_uid) {
    std::lock_guard<std::mutex> guard(mutex_);
    shared_archive_path_ = std::move(archive_directory_path);
    shared_archive_owner_uid_ = expected_archive_owner_uid;
    initialized_ = false;
    return true;
}

bool PosixRomDiagnosticSpool::Initialize() try {
    std::lock_guard<std::mutex> guard(mutex_);
    initialized_ = false;
    if (directory_path_.empty()) return false;
    Fd directory(open(directory_path_.c_str(),
                      O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW));
    if (directory.value < 0 || !PrivateDirectory(directory.value)) return false;
    Fd lock(OpenLock(directory.value));
    if (lock.value < 0 || flock(lock.value, LOCK_EX) != 0) return false;
    const bool ok = RemoveAbandonedTemps(directory.value) &&
        EnforceBudget(directory.value, max_bytes_, 0, 0,
                      shared_archive_path_, shared_archive_owner_uid_);
    (void)flock(lock.value, LOCK_UN);
    initialized_ = ok;
    return ok;
} catch (...) {
    initialized_ = false;
    return false;
}

bool PosixRomDiagnosticSpool::Append(const RomDiagnosticRecord& record) try {
    std::lock_guard<std::mutex> guard(mutex_);
    if (!initialized_) return false;
    std::vector<std::uint8_t> encoded;
    if (!RomDiagnosticRecordCodec::Encode(record, &encoded) || encoded.size()>max_bytes_) return false;
    Fd directory(open(directory_path_.c_str(),
                      O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW));
    if (directory.value < 0 || !PrivateDirectory(directory.value)) return false;
    Fd lock(OpenLock(directory.value));
    if (lock.value < 0 || flock(lock.value, LOCK_EX) != 0) return false;
    bool ok = RemoveAbandonedTemps(directory.value);
    if (ok) {
        struct stat existing{};
        if (fstatat(directory.value, (record.record_id + kRecordSuffix).c_str(),
                    &existing, AT_SYMLINK_NOFOLLOW) == 0) {
            // An identical retry does not add bytes and needs no reservation.
            ok = AppendLocked(directory.value, record, encoded) &&
                 EnforceBudget(directory.value, max_bytes_, 0, 0,
                               shared_archive_path_, shared_archive_owner_uid_);
        } else if (errno == ENOENT) {
            // Reserve space before publication so neither pool temporarily
            // exceeds its byte or record ceiling during append.
            ok = EnforceBudget(directory.value, max_bytes_, encoded.size(), 1,
                               shared_archive_path_, shared_archive_owner_uid_,
                               record.record_id) &&
                 AppendLocked(directory.value, record, encoded);
        } else {
            ok = false;
        }
    }
    if (ok) {
        std::vector<std::uint8_t> retained;
        ok = ReadExisting(directory.value, record.record_id + kRecordSuffix, &retained) &&
             retained == encoded;
    }
    (void)flock(lock.value, LOCK_UN);
    // A rejected duplicate-ID conflict or other append-level failure must not
    // invalidate an otherwise usable spool. Initialization is rechecked on
    // the next explicit Initialize/ReadAll operation.
    return ok;
} catch (...) {
    initialized_ = false;
    return false;
}

bool PosixRomDiagnosticSpool::ReadAll(
        std::vector<RomDiagnosticRecord>* records, std::size_t max_records) try {
    if (records == nullptr) return false;
    records->clear();
    if (max_records == 0) return true;
    max_records = std::min(max_records, kMaxRecords);
    if (!Initialize()) return false;

    std::lock_guard<std::mutex> guard(mutex_);
    Fd directory(open(directory_path_.c_str(),
                      O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW));
    if (directory.value < 0 || !PrivateDirectory(directory.value)) return false;
    Fd lock(OpenLock(directory.value));
    if (lock.value < 0 || flock(lock.value, LOCK_EX) != 0) return false;
    std::vector<StoredRecord> stored; std::uint64_t total=0;
    bool ok = ScanRecords(directory.value,&stored,&total) && total<=max_bytes_;
    if (ok && stored.size()>max_records) { ok=false; errno=E2BIG; }
    if (ok) {
        std::sort(stored.begin(), stored.end(),
                  [](const StoredRecord& a, const StoredRecord& b) {
                      if (a.record.timestamp_unix_ms != b.record.timestamp_unix_ms)
                          return a.record.timestamp_unix_ms < b.record.timestamp_unix_ms;
                      if (a.record.monotonic_elapsed_ms != b.record.monotonic_elapsed_ms)
                          return a.record.monotonic_elapsed_ms < b.record.monotonic_elapsed_ms;
                      if (a.record.sequence != b.record.sequence)
                          return a.record.sequence < b.record.sequence;
                      return a.record.record_id < b.record.record_id;
                  });
        records->reserve(stored.size());
        for (auto& item:stored) records->push_back(std::move(item.record));
    }
    (void)flock(lock.value, LOCK_UN);
    if (!ok) records->clear();
    return ok;
} catch (...) {
    if (records != nullptr) records->clear();
    return false;
}

}  // namespace adamz::diagnostics
