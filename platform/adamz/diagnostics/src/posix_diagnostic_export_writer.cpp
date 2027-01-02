#include "adamz/diagnostics/posix_diagnostic_export_writer.h"

#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

namespace adamz::diagnostics {
namespace {
constexpr char kLock[] = ".adamz-export.lock";
constexpr char kTempPrefix[] = ".adamz-export-tmp-";

struct Fd {
    explicit Fd(int value = -1) : value(value) {}
    ~Fd() { if (value >= 0) close(value); }
    Fd(const Fd&) = delete;
    Fd& operator=(const Fd&) = delete;
    int value;
};

bool SafeName(const std::string& name) {
    if (name.empty() || name.size() > 64 || name.size() <= 5 ||
        name.compare(name.size() - 5, 5, ".json") != 0 ||
        name == kLock || name.compare(0, sizeof(kTempPrefix) - 1,
                                      kTempPrefix) == 0) return false;
    for (unsigned char c : name) {
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.'))
            return false;
    }
    return name != "." && name != "..";
}

bool WriteAll(int fd, const std::string& data) {
    std::size_t done = 0;
    while (done < data.size()) {
        const ssize_t count = write(fd, data.data() + done, data.size() - done);
        if (count < 0 && errno == EINTR) continue;
        if (count <= 0) return false;
        done += static_cast<std::size_t>(count);
    }
    return true;
}

bool ReadExisting(int dirfd, const std::string& name, uid_t owner,
                  std::string* data) {
    Fd file(openat(dirfd, name.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW));
    if (file.value < 0) return false;
    struct stat st{};
    if (fstat(file.value, &st) != 0 || !S_ISREG(st.st_mode) ||
        st.st_uid != owner || st.st_nlink != 1 || (st.st_mode & 0077) != 0 ||
        st.st_size <= 0 ||
        static_cast<std::uint64_t>(st.st_size) > PosixDiagnosticExportWriter::kMaxExportBytes)
        return false;
    data->resize(static_cast<std::size_t>(st.st_size));
    std::size_t done = 0;
    while (done < data->size()) {
        const ssize_t count = pread(file.value, data->data() + done,
                                    data->size() - done, static_cast<off_t>(done));
        if (count < 0 && errno == EINTR) continue;
        if (count <= 0) { data->clear(); return false; }
        done += static_cast<std::size_t>(count);
    }
    return true;
}

bool RemoveTemp(int dirfd, const std::string& name) {
    struct stat st{};
    if (fstatat(dirfd, name.c_str(), &st, AT_SYMLINK_NOFOLLOW) != 0)
        return errno == ENOENT;
    if (!S_ISREG(st.st_mode) || st.st_uid != geteuid() ||
        st.st_nlink != 1 || (st.st_mode & 0077) != 0) return false;
    return unlinkat(dirfd, name.c_str(), 0) == 0;
}
}  // namespace

PosixDiagnosticExportWriter::PosixDiagnosticExportWriter(
        std::string directory_path, uid_t expected_owner_uid)
    : directory_path_(std::move(directory_path)),
      expected_owner_uid_(expected_owner_uid) {}

bool PosixDiagnosticExportWriter::WriteJson(
        const std::string& filename, const std::string& json,
        bool user_confirmed) {
    if (!user_confirmed || !SafeName(filename) || json.empty() ||
        json.size() > kMaxExportBytes || directory_path_.empty()) return false;
    Fd dir(open(directory_path_.c_str(),
                O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW));
    if (dir.value < 0) return false;
    struct stat dst{};
    if (fstat(dir.value, &dst) != 0 || !S_ISDIR(dst.st_mode) ||
        dst.st_uid != expected_owner_uid_ || (dst.st_mode & 0077) != 0)
        return false;

    Fd lock(openat(dir.value, kLock,
                   O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0600));
    struct stat lock_st{};
    if (lock.value < 0 ||
        fchmod(lock.value, 0600) != 0 ||
        fstat(lock.value, &lock_st) != 0 || !S_ISREG(lock_st.st_mode) ||
        lock_st.st_uid != expected_owner_uid_ || lock_st.st_nlink != 1 ||
        (lock_st.st_mode & 0077) != 0 || flock(lock.value, LOCK_EX) != 0)
        return false;

    std::string existing;
    if (fstatat(dir.value, filename.c_str(), &dst, AT_SYMLINK_NOFOLLOW) == 0) {
        // Never overwrite an existing export; a byte-identical retry is safe.
        const bool same = ReadExisting(dir.value, filename, expected_owner_uid_, &existing)
                          && existing == json;
        (void)flock(lock.value, LOCK_UN);
        return same;
    }
    if (errno != ENOENT) { (void)flock(lock.value, LOCK_UN); return false; }

    const std::string temp = std::string(kTempPrefix) + filename;
    if (!RemoveTemp(dir.value, temp)) { (void)flock(lock.value, LOCK_UN); return false; }
    Fd output(openat(dir.value, temp.c_str(),
                     O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600));
    bool ok = output.value >= 0 &&
              (expected_owner_uid_ == geteuid() ||
               fchown(output.value, expected_owner_uid_, dst.st_gid) == 0) &&
              fchmod(output.value, 0600) == 0 &&
              WriteAll(output.value, json) && fdatasync(output.value) == 0;
    struct stat temp_st{};
    if (ok) ok = fstat(output.value, &temp_st) == 0 &&
                 S_ISREG(temp_st.st_mode) && temp_st.st_uid == expected_owner_uid_ &&
                 temp_st.st_nlink == 1 && (temp_st.st_mode & 0077) == 0 &&
                 static_cast<std::size_t>(temp_st.st_size) == json.size();
    if (output.value >= 0) {
        if (close(output.value) != 0) ok = false;
        output.value = -1;
    }
    if (ok) ok = renameat(dir.value, temp.c_str(), dir.value, filename.c_str()) == 0;
    if (ok) ok = fsync(dir.value) == 0;
    if (!ok) (void)RemoveTemp(dir.value, temp);
    (void)flock(lock.value, LOCK_UN);
    return ok;
}

}  // namespace adamz::diagnostics
