#include "adamz/backup/posix_backup_metadata_store.h"

#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <fcntl.h>
#include <iomanip>
#include <locale>
#include <set>
#include <sstream>
#include <sys/stat.h>
#include <unistd.h>
#include <utility>

namespace adamz::backup {
namespace {

constexpr char kStoreMagic[] = "ADAMZ_BACKUP_META_V1";
constexpr std::size_t kMaxStoreBytes = 256 * 1024;

core::Error MakeError(core::ErrorCode code, const std::string& message) {
    return {code, message, "backup-metadata-store", false, false};
}

std::uint64_t Fnv1a64(const std::string& data) {
    std::uint64_t h = 14695981039346656037ULL;
    for (unsigned char c : data) { h ^= c; h *= 1099511628211ULL; }
    return h;
}

std::string ToHex64(std::uint64_t v) {
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << std::hex << std::setfill('0') << std::setw(16) << v;
    return out.str();
}

std::string ParentDir(const std::string& path) {
    const auto slash = path.find_last_of('/');
    if (slash == std::string::npos) return ".";
    return slash == 0 ? "/" : path.substr(0, slash);
}

bool WriteAll(int fd, const char* data, std::size_t size) {
    while (size > 0) {
        const ssize_t n = write(fd, data, size);
        if (n < 0) { if (errno == EINTR) continue; return false; }
        if (n == 0) return false;
        data += n; size -= static_cast<std::size_t>(n);
    }
    return true;
}

bool ReadAll(int fd, std::string& out, std::size_t size) {
    out.clear(); out.reserve(size);
    char buf[1024];
    while (out.size() < size) {
        const std::size_t chunk = std::min(sizeof(buf), size - out.size());
        const ssize_t n = read(fd, buf, chunk);
        if (n < 0) { if (errno == EINTR) continue; return false; }
        if (n == 0) return false;
        out.append(buf, static_cast<std::size_t>(n));
    }
    return true;
}

std::string Serialize(const std::vector<BackupManifestRecord>& records) {
    std::ostringstream body;
    body.imbue(std::locale::classic());
    body << records.size() << '\n';
    for (const auto& r : records) {
        body << std::quoted(r.backup_id) << ' ' << r.created_at_unix_seconds << ' '
             << std::quoted(r.hardware_id) << ' ' << std::quoted(r.destination_reference) << ' '
             << r.total_bytes << ' ' << std::quoted(r.sha256) << ' '
             << (r.integrity_verified ? 1 : 0) << ' ' << std::quoted(r.note) << ' '
             << r.partitions.size();
        for (const auto& p : r.partitions) body << ' ' << std::quoted(p);
        body << '\n';
    }
    const std::string payload = body.str();
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << kStoreMagic << ' ' << payload.size() << ' ' << ToHex64(Fnv1a64(payload)) << '\n'
        << payload;
    return out.str();
}

core::Result<std::vector<BackupManifestRecord>> Deserialize(const std::string& data) {
    const auto nl = data.find('\n');
    if (nl == std::string::npos) {
        return core::Result<std::vector<BackupManifestRecord>>::Failure(
            MakeError(core::ErrorCode::kIntegrityFailure, "Missing backup meta header"));
    }
    std::istringstream header(data.substr(0, nl));
    header.imbue(std::locale::classic());
    std::string magic, sum;
    std::size_t len = 0;
    if (!(header >> magic >> len >> sum) || magic != kStoreMagic || sum.size() != 16) {
        return core::Result<std::vector<BackupManifestRecord>>::Failure(
            MakeError(core::ErrorCode::kIntegrityFailure, "Malformed backup meta header"));
    }
    const std::string payload = data.substr(nl + 1);
    if (payload.size() != len || ToHex64(Fnv1a64(payload)) != sum) {
        return core::Result<std::vector<BackupManifestRecord>>::Failure(
            MakeError(core::ErrorCode::kIntegrityFailure, "Backup meta checksum mismatch"));
    }
    std::istringstream in(payload);
    in.imbue(std::locale::classic());
    std::size_t count = 0;
    if (!(in >> count) || count > kMaxIndexedBackups) {
        return core::Result<std::vector<BackupManifestRecord>>::Failure(
            MakeError(core::ErrorCode::kIntegrityFailure, "Invalid backup meta count"));
    }
    std::vector<BackupManifestRecord> out;
    std::set<std::string> seen;
    out.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        BackupManifestRecord r;
        int verified = 0;
        std::size_t pcount = 0;
        if (!(in >> std::quoted(r.backup_id) >> r.created_at_unix_seconds >>
              std::quoted(r.hardware_id) >> std::quoted(r.destination_reference) >>
              r.total_bytes >> std::quoted(r.sha256) >> verified >>
              std::quoted(r.note) >> pcount) ||
            (verified != 0 && verified != 1) || pcount == 0 || pcount > 64) {
            return core::Result<std::vector<BackupManifestRecord>>::Failure(
                MakeError(core::ErrorCode::kIntegrityFailure, "Malformed backup meta record"));
        }
        r.integrity_verified = (verified == 1);
        for (std::size_t j = 0; j < pcount; ++j) {
            std::string part;
            if (!(in >> std::quoted(part))) {
                return core::Result<std::vector<BackupManifestRecord>>::Failure(
                    MakeError(core::ErrorCode::kIntegrityFailure, "Malformed backup partition"));
            }
            r.partitions.push_back(std::move(part));
        }
        if (!ValidateBackupManifestRecord(r).ok() || !seen.insert(r.backup_id).second) {
            return core::Result<std::vector<BackupManifestRecord>>::Failure(
                MakeError(core::ErrorCode::kIntegrityFailure, "Invalid or duplicate backup meta"));
        }
        out.push_back(std::move(r));
    }
    in >> std::ws;
    if (!in.eof()) {
        return core::Result<std::vector<BackupManifestRecord>>::Failure(
            MakeError(core::ErrorCode::kIntegrityFailure, "Trailing backup meta bytes"));
    }
    return core::Result<std::vector<BackupManifestRecord>>::Success(std::move(out));
}

}  // namespace

PosixBackupMetadataStore::PosixBackupMetadataStore(std::string path) : path_(std::move(path)) {}

core::Result<std::vector<BackupManifestRecord>> PosixBackupMetadataStore::Load() const {
    if (path_.empty()) {
        return core::Result<std::vector<BackupManifestRecord>>::Failure(
            MakeError(core::ErrorCode::kInvalidArgument, "Store path empty"));
    }
    const int fd = open(path_.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0) {
        if (errno == ENOENT) return core::Result<std::vector<BackupManifestRecord>>::Success({});
        return core::Result<std::vector<BackupManifestRecord>>::Failure(
            MakeError(core::ErrorCode::kIoFailure, "Failed to open backup meta store"));
    }
    struct stat st {};
    const bool safe = fstat(fd, &st) == 0 && S_ISREG(st.st_mode) &&
                      st.st_nlink == 1 && (st.st_mode & (S_IRWXG | S_IRWXO)) == 0 &&
                      st.st_size > 0 && static_cast<std::uint64_t>(st.st_size) <= kMaxStoreBytes;
    std::string data;
    const bool ok = safe && ReadAll(fd, data, static_cast<std::size_t>(st.st_size));
    close(fd);
    if (!ok) {
        return core::Result<std::vector<BackupManifestRecord>>::Failure(
            MakeError(core::ErrorCode::kIntegrityFailure, "Backup meta safety/read failure"));
    }
    return Deserialize(data);
}

core::Result<bool> PosixBackupMetadataStore::Save(
    const std::vector<BackupManifestRecord>& records) const {
    if (path_.empty() || records.size() > kMaxIndexedBackups) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kInvalidArgument, "Invalid backup meta save request"));
    }
    std::set<std::string> seen;
    for (const auto& r : records) {
        auto v = ValidateBackupManifestRecord(r);
        if (!v.ok() || !seen.insert(r.backup_id).second) {
            return core::Result<bool>::Failure(
                MakeError(core::ErrorCode::kInvalidArgument, "Invalid or duplicate backup meta"));
        }
    }
    const std::string data = Serialize(records);
    if (data.empty() || data.size() > kMaxStoreBytes) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kStorageFull, "Serialized backup meta too large"));
    }
    std::string tmpl = path_ + ".tmp.XXXXXX";
    std::vector<char> temp_path(tmpl.begin(), tmpl.end());
    temp_path.push_back('\0');
    const int fd = mkstemp(temp_path.data());
    if (fd < 0) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kIoFailure, "Failed to create temp backup meta file"));
    }
    const std::string actual(temp_path.data());
    const int flags = fcntl(fd, F_GETFD);
    const bool ok = flags >= 0 && fcntl(fd, F_SETFD, flags | FD_CLOEXEC) == 0 &&
                    fchmod(fd, S_IRUSR | S_IWUSR) == 0 &&
                    WriteAll(fd, data.data(), data.size()) && fsync(fd) == 0;
    const bool closed = close(fd) == 0;
    bool committed = ok && closed && rename(actual.c_str(), path_.c_str()) == 0;
    if (committed) {
        const int dir_fd = open(ParentDir(path_).c_str(), O_RDONLY | O_CLOEXEC | O_DIRECTORY | O_NOFOLLOW);
        committed = dir_fd >= 0 && fsync(dir_fd) == 0;
        if (dir_fd >= 0) close(dir_fd);
    }
    if (!committed) {
        // adamz-audit-allow: SA-SYS-001 reason=best-effort temp cleanup on already-failed commit
        (void)unlink(actual.c_str());
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kIoFailure, "Failed to commit backup meta store"));
    }
    return core::Result<bool>::Success(true);
}

}  // namespace adamz::backup
