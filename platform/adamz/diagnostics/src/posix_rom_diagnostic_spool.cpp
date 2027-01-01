#include "adamz/diagnostics/posix_rom_diagnostic_spool.h"

#include <algorithm>
#include <cerrno>
#include <cstring>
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

bool RemoveAbandonedTemps(int dirfd) {
    const int duplicate = dup(dirfd);
    if (duplicate < 0) return false;
    DIR* directory = fdopendir(duplicate);
    if (directory == nullptr) { close(duplicate); return false; }
    bool ok = true;
    errno = 0;
    while (dirent* entry = readdir(directory)) {
        const std::string name(entry->d_name);
        if (name.compare(0, sizeof(kTempPrefix) - 1, kTempPrefix) != 0) continue;
        struct stat st{};
        if (fstatat(dirfd, name.c_str(), &st, AT_SYMLINK_NOFOLLOW) != 0) {
            if (errno == ENOENT) continue;
            ok = false; break;
        }
        if (!S_ISREG(st.st_mode) || st.st_uid != geteuid() ||
            st.st_nlink != 1 || (st.st_mode & 0077) != 0) {
            errno = EPERM; ok = false; break;
        }
        if (unlinkat(dirfd, name.c_str(), 0) != 0) { ok = false; break; }
        errno = 0;
    }
    if (errno != 0) ok = false;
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
        (void)unlinkat(dirfd, temp_name.c_str(), 0);
        (void)fsync(dirfd);
    }
    return ok;
}
}  // namespace

PosixRomDiagnosticSpool::PosixRomDiagnosticSpool(std::string path)
    : directory_path_(std::move(path)) {}

bool PosixRomDiagnosticSpool::Initialize() try {
    std::lock_guard<std::mutex> guard(mutex_);
    initialized_ = false;
    if (directory_path_.empty()) return false;
    Fd directory(open(directory_path_.c_str(),
                      O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW));
    if (directory.value < 0 || !PrivateDirectory(directory.value)) return false;
    Fd lock(OpenLock(directory.value));
    if (lock.value < 0 || flock(lock.value, LOCK_EX) != 0) return false;
    const bool ok = RemoveAbandonedTemps(directory.value);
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
    if (!RomDiagnosticRecordCodec::Encode(record, &encoded)) return false;
    Fd directory(open(directory_path_.c_str(),
                      O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW));
    if (directory.value < 0 || !PrivateDirectory(directory.value)) return false;
    Fd lock(OpenLock(directory.value));
    if (lock.value < 0 || flock(lock.value, LOCK_EX) != 0) return false;
    bool ok = RemoveAbandonedTemps(directory.value) &&
              AppendLocked(directory.value, record, encoded);
    (void)flock(lock.value, LOCK_UN);
    if (!ok) initialized_ = false;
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
    const int duplicate = dup(directory.value);
    if (duplicate < 0) { (void)flock(lock.value, LOCK_UN); return false; }
    DIR* stream = fdopendir(duplicate);
    if (stream == nullptr) {
        close(duplicate); (void)flock(lock.value, LOCK_UN); return false;
    }

    bool ok = true;
    errno = 0;
    while (dirent* entry = readdir(stream)) {
        const std::string name(entry->d_name);
        if (name.size() <= sizeof(kRecordSuffix) - 1 ||
            name.compare(name.size() - (sizeof(kRecordSuffix) - 1),
                         sizeof(kRecordSuffix) - 1, kRecordSuffix) != 0) continue;
        const std::string id = name.substr(0, name.size() - (sizeof(kRecordSuffix) - 1));
        if (!SafeId(id)) { ok = false; errno = EINVAL; break; }
        struct stat st{};
        if (fstatat(directory.value, name.c_str(), &st, AT_SYMLINK_NOFOLLOW) != 0 ||
            !S_ISREG(st.st_mode) || st.st_uid != geteuid() || st.st_nlink != 1 ||
            (st.st_mode & 0077) != 0) { ok = false; errno = EPERM; break; }
        std::vector<std::uint8_t> bytes;
        if (!ReadExisting(directory.value, name, &bytes)) { ok = false; break; }
        RomDiagnosticRecord record;
        if (!RomDiagnosticRecordCodec::Decode(bytes.data(), bytes.size(), &record) ||
            record.record_id != id) { ok = false; errno = EINVAL; break; }
        records->push_back(std::move(record));
        if (records->size() > max_records) { ok = false; errno = E2BIG; break; }
        errno = 0;
    }
    if (errno != 0) ok = false;
    closedir(stream);
    (void)flock(lock.value, LOCK_UN);
    if (!ok) records->clear();
    return ok;
} catch (...) {
    if (records != nullptr) records->clear();
    return false;
}

}  // namespace adamz::diagnostics
