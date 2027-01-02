#include "adamz/diagnostics/posix_rom_diagnostic_archive_sink.h"
#include "adamz/diagnostics/posix_diagnostics_retention_manager.h"

#include <cerrno>
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#include <utility>
#include <vector>

namespace adamz::diagnostics {
namespace {
constexpr char kLock[] = "boot-diagnostics.lock";
constexpr char kSuffix[] = ".azdr";
constexpr char kTempPrefix[] = ".rom-import-tmp-";

struct Fd {
    explicit Fd(int value = -1) : fd(value) {}
    ~Fd() { if (fd >= 0) close(fd); }
    Fd(const Fd&) = delete;
    Fd& operator=(const Fd&) = delete;
    int fd;
};

bool ReadExisting(int dirfd, const std::string& name,
                  std::vector<std::uint8_t>* bytes,
                  nlink_t expected_links = 1) {
    Fd file(openat(dirfd, name.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW));
    if (file.fd < 0) return false;
    struct stat st{};
    if (fstat(file.fd, &st) != 0 || !S_ISREG(st.st_mode) ||
        st.st_uid != geteuid() || st.st_nlink != expected_links ||
        (st.st_mode & 0077) != 0 || st.st_size <= 0 ||
        static_cast<std::uint64_t>(st.st_size) >
            RomDiagnosticRecordCodec::kMaxEncodedBytes) return false;
    bytes->resize(static_cast<std::size_t>(st.st_size));
    std::size_t offset = 0;
    while (offset < bytes->size()) {
        const ssize_t count = pread(file.fd, bytes->data() + offset,
                                    bytes->size() - offset,
                                    static_cast<off_t>(offset));
        if (count < 0 && errno == EINTR) continue;
        if (count <= 0) return false;
        offset += static_cast<std::size_t>(count);
    }
    return true;
}

bool WriteAll(int fd, const std::uint8_t* bytes, std::size_t size) {
    std::size_t offset = 0;
    while (offset < size) {
        const ssize_t count = write(fd, bytes + offset, size - offset);
        if (count < 0 && errno == EINTR) continue;
        if (count <= 0) return false;
        offset += static_cast<std::size_t>(count);
    }
    return true;
}
}  // namespace

PosixRomDiagnosticArchiveSink::PosixRomDiagnosticArchiveSink(
        std::string path, std::string rom_spool_directory,
        uid_t rom_spool_owner_uid)
    : archive_directory_(std::move(path)),
      rom_spool_directory_(std::move(rom_spool_directory)),
      rom_spool_owner_uid_(rom_spool_owner_uid) {}

bool PosixRomDiagnosticArchiveSink::Commit(
        const RomDiagnosticRecord& record) try {
    if (archive_directory_.empty()) return false;
    std::vector<std::uint8_t> encoded;
    if (!RomDiagnosticRecordCodec::Encode(record, &encoded)) return false;

    Fd directory(open(archive_directory_.c_str(),
                      O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW));
    if (directory.fd < 0) return false;
    Fd spool_directory(rom_spool_directory_.empty() ? -1 :
        open(rom_spool_directory_.c_str(),
             O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW));
    if (!rom_spool_directory_.empty() && spool_directory.fd < 0) return false;
    struct stat directory_stat{};
    if (fstat(directory.fd, &directory_stat) != 0 ||
        !S_ISDIR(directory_stat.st_mode) ||
        directory_stat.st_uid != geteuid() ||
        (directory_stat.st_mode & 0077) != 0) return false;

    if (spool_directory.fd >= 0) {
        struct stat spool_stat{};
        if (fstat(spool_directory.fd, &spool_stat) != 0 ||
            !S_ISDIR(spool_stat.st_mode) ||
            spool_stat.st_uid != rom_spool_owner_uid_ ||
            (spool_stat.st_mode & 0077) != 0) return false;
    }
    Fd lock(openat(directory.fd, kLock,
                   O_RDWR | O_CLOEXEC | O_NOFOLLOW));
    struct stat lock_stat{};
    if (lock.fd < 0 || fstat(lock.fd, &lock_stat) != 0 ||
        !S_ISREG(lock_stat.st_mode) || lock_stat.st_uid != geteuid() ||
        lock_stat.st_nlink != 1 || (lock_stat.st_mode & 0077) != 0 ||
        flock(lock.fd, LOCK_EX) != 0) return false;

    auto make_room = [&]() {
        if (spool_directory.fd >= 0) {
            // ImportAvailable holds the ROM spool lock before entering Commit;
            // this function acquires the archive lock second, preserving the
            // global spool -> archive lock order.
            return PosixDiagnosticsRetentionManager::MakeRoomGlobalLocked(
                directory.fd, spool_directory.fd, rom_spool_owner_uid_,
                encoded.size(), record.record_id);
        }
        return PosixDiagnosticsRetentionManager::MakeRoomLocked(
            directory.fd, encoded.size());
    };
    const std::string final_name = record.record_id + kSuffix;
    struct stat final_stat{};
    if (fstatat(directory.fd, final_name.c_str(), &final_stat,
                AT_SYMLINK_NOFOLLOW) == 0) {
        const std::string temp_name = std::string(kTempPrefix) + record.record_id;
        struct stat temp_stat{};
        const bool has_linked_temp =
            fstatat(directory.fd, temp_name.c_str(), &temp_stat,
                    AT_SYMLINK_NOFOLLOW) == 0;
        if (!has_linked_temp && errno != ENOENT) {
            (void)flock(lock.fd, LOCK_UN);
            return false;
        }
        if (has_linked_temp &&
            (!S_ISREG(temp_stat.st_mode) || temp_stat.st_uid != geteuid() ||
             temp_stat.st_nlink != 2 || (temp_stat.st_mode & 0077) != 0 ||
             temp_stat.st_dev != final_stat.st_dev ||
             temp_stat.st_ino != final_stat.st_ino)) {
            (void)flock(lock.fd, LOCK_UN);
            return false;
        }
        std::vector<std::uint8_t> existing;
        const bool identical =
            ReadExisting(directory.fd, final_name, &existing,
                         has_linked_temp ? 2 : 1) && existing == encoded;
        if (!identical) {
            (void)flock(lock.fd, LOCK_UN);
            return false;
        }
        if (has_linked_temp &&
            (unlinkat(directory.fd, temp_name.c_str(), 0) != 0 ||
             fsync(directory.fd) != 0)) {
            (void)flock(lock.fd, LOCK_UN);
            return false;
        }
        const bool durable = fsync(directory.fd) == 0;
        (void)flock(lock.fd, LOCK_UN);
        return durable;
    }
    if (errno != ENOENT) {
        (void)flock(lock.fd, LOCK_UN);
        return false;
    }

    const std::string temp_name = std::string(kTempPrefix) + record.record_id;
    struct stat stale_stat{};
    if (fstatat(directory.fd, temp_name.c_str(), &stale_stat,
                AT_SYMLINK_NOFOLLOW) == 0) {
        if (!S_ISREG(stale_stat.st_mode) || stale_stat.st_uid != geteuid() ||
            stale_stat.st_nlink != 1 || (stale_stat.st_mode & 0077) != 0) {
            (void)flock(lock.fd, LOCK_UN);
            return false;
        }
        std::vector<std::uint8_t> stale_bytes;
        const bool complete = ReadExisting(directory.fd, temp_name, &stale_bytes);
        if (complete && stale_bytes == encoded) {
            if (!make_room()) {
                (void)flock(lock.fd, LOCK_UN);
                return false;
            }
            const bool published = linkat(directory.fd, temp_name.c_str(),
                                          directory.fd, final_name.c_str(), 0) == 0;
            if (published && fsync(directory.fd) == 0 &&
                unlinkat(directory.fd, temp_name.c_str(), 0) == 0 &&
                fsync(directory.fd) == 0) {
                (void)flock(lock.fd, LOCK_UN);
                return true;
            }
            (void)flock(lock.fd, LOCK_UN);
            return false;
        }
        // A partial temporary from a crash before fdatasync/publication is
        // not a committed diagnostic record. Remove only the verified private
        // single-link temp; never touch a final record.
        if (unlinkat(directory.fd, temp_name.c_str(), 0) != 0 ||
            fsync(directory.fd) != 0) {
            (void)flock(lock.fd, LOCK_UN);
            return false;
        }
    } else if (errno != ENOENT) {
        (void)flock(lock.fd, LOCK_UN);
        return false;
    }
    if (!make_room()) {
        (void)flock(lock.fd, LOCK_UN);
        return false;
    }
    Fd temp(openat(directory.fd, temp_name.c_str(),
                   O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600));
    bool ok = temp.fd >= 0;
    if (ok) ok = fchmod(temp.fd, 0600) == 0 &&
                 WriteAll(temp.fd, encoded.data(), encoded.size()) &&
                 fdatasync(temp.fd) == 0;
    struct stat temp_stat{};
    if (ok) ok = fstat(temp.fd, &temp_stat) == 0 &&
                 S_ISREG(temp_stat.st_mode) && temp_stat.st_uid == geteuid() &&
                 temp_stat.st_nlink == 1 && (temp_stat.st_mode & 0077) == 0 &&
                 static_cast<std::size_t>(temp_stat.st_size) == encoded.size();
    if (ok) ok = linkat(directory.fd, temp_name.c_str(),
                        directory.fd, final_name.c_str(), 0) == 0;
    if (ok) ok = fsync(directory.fd) == 0;
    if (unlinkat(directory.fd, temp_name.c_str(), 0) != 0) ok = false;
    if (ok) ok = fsync(directory.fd) == 0;
    (void)flock(lock.fd, LOCK_UN);
    return ok;
} catch (...) {
    return false;
}

}  // namespace adamz::diagnostics
