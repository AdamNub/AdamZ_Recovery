#include "adamz/backup/posix_backup_schedule_store.h"

#include <algorithm>
#include <cerrno>
#include <cstdint>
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

constexpr char kStoreMagic[] = "ADAMZ_BACKUP_SCHEDULE_V1";
constexpr std::size_t kMaxStoreBytes = 64 * 1024;

core::Error MakeError(core::ErrorCode code, const std::string& message) {
    return {code, message, "backup-schedule-store", false, false};
}

std::uint64_t Fnv1a64(const std::string& data) {
    std::uint64_t hash = 14695981039346656037ULL;
    for (unsigned char c : data) {
        hash ^= static_cast<std::uint64_t>(c);
        hash *= 1099511628211ULL;
    }
    return hash;
}

std::string ToHex64(std::uint64_t value) {
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << std::hex << std::setfill('0') << std::setw(16) << value;
    return out.str();
}

std::string ParentDirectory(const std::string& path) {
    const auto slash = path.find_last_of('/');
    if (slash == std::string::npos) return ".";
    if (slash == 0) return "/";
    return path.substr(0, slash);
}

bool WriteAll(int fd, const char* data, std::size_t size) {
    while (size > 0) {
        const ssize_t written = write(fd, data, size);
        if (written < 0) {
            if (errno == EINTR) continue;
            return false;
        }
        if (written == 0) return false;
        data += written;
        size -= static_cast<std::size_t>(written);
    }
    return true;
}

bool ReadAll(int fd, std::string& out, std::size_t size) {
    out.clear();
    out.reserve(size);
    char buf[1024];
    while (out.size() < size) {
        const std::size_t chunk = std::min(sizeof(buf), size - out.size());
        const ssize_t n = read(fd, buf, chunk);
        if (n < 0) {
            if (errno == EINTR) continue;
            return false;
        }
        if (n == 0) return false;
        out.append(buf, static_cast<std::size_t>(n));
    }
    return true;
}

std::string Serialize(const std::vector<BackupSchedulePolicy>& policies) {
    std::ostringstream body;
    body.imbue(std::locale::classic());
    body << policies.size() << '\n';
    for (const auto& p : policies) {
        body << std::quoted(p.schedule_id) << ' '
             << (p.enabled ? 1 : 0) << ' '
             << p.interval_hours << ' '
             << p.min_battery_percent << ' '
             << (p.require_charging ? 1 : 0) << ' '
             << (p.require_verified_identity ? 1 : 0) << ' '
             << p.max_retained_backups << ' '
             << p.last_run_unix_seconds << ' '
             << std::quoted(p.destination_reference) << ' '
             << p.partitions.size();
        for (const auto& part : p.partitions) {
            body << ' ' << std::quoted(part);
        }
        body << '\n';
    }
    const std::string payload = body.str();
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << kStoreMagic << ' ' << payload.size() << ' ' << ToHex64(Fnv1a64(payload)) << '\n'
        << payload;
    return out.str();
}

core::Result<std::vector<BackupSchedulePolicy>> Deserialize(const std::string& data) {
    const auto nl = data.find('\n');
    if (nl == std::string::npos) {
        return core::Result<std::vector<BackupSchedulePolicy>>::Failure(
            MakeError(core::ErrorCode::kIntegrityFailure, "Missing schedule header"));
    }
    std::istringstream header(data.substr(0, nl));
    header.imbue(std::locale::classic());
    std::string magic;
    std::size_t expected_len = 0;
    std::string expected_sum;
    if (!(header >> magic >> expected_len >> expected_sum) ||
        magic != kStoreMagic || expected_sum.size() != 16) {
        return core::Result<std::vector<BackupSchedulePolicy>>::Failure(
            MakeError(core::ErrorCode::kIntegrityFailure, "Malformed schedule header"));
    }
    header >> std::ws;
    if (!header.eof()) {
        return core::Result<std::vector<BackupSchedulePolicy>>::Failure(
            MakeError(core::ErrorCode::kIntegrityFailure, "Unexpected header tokens"));
    }

    const std::string payload = data.substr(nl + 1);
    if (payload.size() != expected_len || ToHex64(Fnv1a64(payload)) != expected_sum) {
        return core::Result<std::vector<BackupSchedulePolicy>>::Failure(
            MakeError(core::ErrorCode::kIntegrityFailure, "Schedule checksum mismatch"));
    }

    std::istringstream in(payload);
    in.imbue(std::locale::classic());
    std::size_t count = 0;
    if (!(in >> count) || count > kMaxBackupSchedules) {
        return core::Result<std::vector<BackupSchedulePolicy>>::Failure(
            MakeError(core::ErrorCode::kIntegrityFailure, "Invalid schedule count"));
    }

    std::vector<BackupSchedulePolicy> policies;
    std::set<std::string> seen_ids;
    policies.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        BackupSchedulePolicy p;
        int enabled = 0, req_charging = 0, req_verified = 0;
        std::size_t part_count = 0;
        if (!(in >> std::quoted(p.schedule_id) >> enabled >> p.interval_hours >>
              p.min_battery_percent >> req_charging >> req_verified >>
              p.max_retained_backups >> p.last_run_unix_seconds >>
              std::quoted(p.destination_reference) >> part_count)) {
            return core::Result<std::vector<BackupSchedulePolicy>>::Failure(
                MakeError(core::ErrorCode::kIntegrityFailure, "Malformed schedule record"));
        }
        if ((enabled != 0 && enabled != 1) ||
            (req_charging != 0 && req_charging != 1) ||
            (req_verified != 0 && req_verified != 1) ||
            part_count == 0 || part_count > kMaxScheduledPartitions) {
            return core::Result<std::vector<BackupSchedulePolicy>>::Failure(
                MakeError(core::ErrorCode::kIntegrityFailure, "Invalid schedule flag or count"));
        }
        p.enabled = (enabled == 1);
        p.require_charging = (req_charging == 1);
        p.require_verified_identity = (req_verified == 1);
        p.partitions.reserve(part_count);
        for (std::size_t j = 0; j < part_count; ++j) {
            std::string part;
            if (!(in >> std::quoted(part))) {
                return core::Result<std::vector<BackupSchedulePolicy>>::Failure(
                    MakeError(core::ErrorCode::kIntegrityFailure, "Malformed partition entry"));
            }
            p.partitions.push_back(std::move(part));
        }
        if (!ValidateBackupSchedulePolicy(p).ok() || !seen_ids.insert(p.schedule_id).second) {
            return core::Result<std::vector<BackupSchedulePolicy>>::Failure(
                MakeError(core::ErrorCode::kIntegrityFailure,
                          "Persisted schedule failed validation or duplicated ID"));
        }
        policies.push_back(std::move(p));
    }

    in >> std::ws;
    if (!in.eof()) {
        return core::Result<std::vector<BackupSchedulePolicy>>::Failure(
            MakeError(core::ErrorCode::kIntegrityFailure, "Unexpected trailing schedule bytes"));
    }
    return core::Result<std::vector<BackupSchedulePolicy>>::Success(std::move(policies));
}

}  // namespace

PosixBackupScheduleStore::PosixBackupScheduleStore(std::string path)
    : path_(std::move(path)) {}

core::Result<std::vector<BackupSchedulePolicy>> PosixBackupScheduleStore::Load() const {
    if (path_.empty()) {
        return core::Result<std::vector<BackupSchedulePolicy>>::Failure(
            MakeError(core::ErrorCode::kInvalidArgument, "Schedule store path is empty"));
    }
    const int fd = open(path_.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0) {
        if (errno == ENOENT) {
            return core::Result<std::vector<BackupSchedulePolicy>>::Success({});
        }
        return core::Result<std::vector<BackupSchedulePolicy>>::Failure(
            MakeError(core::ErrorCode::kIoFailure, "Failed to open schedule store"));
    }
    struct stat st {};
    const bool safe = fstat(fd, &st) == 0 && S_ISREG(st.st_mode) &&
                      st.st_uid == geteuid() && st.st_nlink == 1 && (st.st_mode & (S_IRWXG | S_IRWXO)) == 0 &&
                      st.st_size > 0 && static_cast<std::uint64_t>(st.st_size) <= kMaxStoreBytes;
    std::string data;
    const bool read_ok = safe && ReadAll(fd, data, static_cast<std::size_t>(st.st_size));
    close(fd);
    if (!read_ok) {
        return core::Result<std::vector<BackupSchedulePolicy>>::Failure(
            MakeError(core::ErrorCode::kIntegrityFailure, "Schedule store safety/read failure"));
    }
    return Deserialize(data);
}

core::Result<bool> PosixBackupScheduleStore::Save(
    const std::vector<BackupSchedulePolicy>& policies) const {
    if (path_.empty() || policies.size() > kMaxBackupSchedules) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kInvalidArgument, "Invalid schedule store path or count"));
    }
    std::set<std::string> seen_ids;
    for (const auto& p : policies) {
        auto valid = ValidateBackupSchedulePolicy(p);
        if (!valid.ok() || !seen_ids.insert(p.schedule_id).second) {
            return core::Result<bool>::Failure(
                MakeError(core::ErrorCode::kInvalidArgument,
                          "Schedule policy invalid or duplicate ID"));
        }
    }

    const std::string data = Serialize(policies);
    if (data.empty() || data.size() > kMaxStoreBytes) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kStorageFull, "Serialized schedule exceeds limit"));
    }

    std::string tmpl = path_ + ".tmp.XXXXXX";
    std::vector<char> temp_path(tmpl.begin(), tmpl.end());
    temp_path.push_back('\0');
    const int fd = mkstemp(temp_path.data());
    if (fd < 0) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kIoFailure, "Failed to create temporary schedule file"));
    }
    const std::string actual_temp(temp_path.data());
    const int flags = fcntl(fd, F_GETFD);
    const bool ok = flags >= 0 && fcntl(fd, F_SETFD, flags | FD_CLOEXEC) == 0 &&
                    fchmod(fd, S_IRUSR | S_IWUSR) == 0 &&
                    WriteAll(fd, data.data(), data.size()) && fsync(fd) == 0;
    const bool close_ok = close(fd) == 0;
    bool committed = ok && close_ok && rename(actual_temp.c_str(), path_.c_str()) == 0;
    if (committed) {
        const int dir_fd = open(ParentDirectory(path_).c_str(),
                                O_RDONLY | O_CLOEXEC | O_DIRECTORY | O_NOFOLLOW);
        committed = dir_fd >= 0 && fsync(dir_fd) == 0;
        if (dir_fd >= 0) close(dir_fd);
    }
    if (!committed) {
        // adamz-audit-allow: SA-SYS-001 reason=best-effort temp cleanup on already-failed commit
        (void)unlink(actual_temp.c_str());
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kIoFailure, "Failed to commit schedule store"));
    }
    return core::Result<bool>::Success(true);
}

}  // namespace adamz::backup
