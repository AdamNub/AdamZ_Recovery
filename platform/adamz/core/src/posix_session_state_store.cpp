#include "adamz/core/posix_session_state_store.h"

#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <fcntl.h>
#include <iomanip>
#include <locale>
#include <sstream>
#include <sys/stat.h>
#include <unistd.h>
#include <utility>
#include <vector>

namespace adamz::core {
namespace {

constexpr char kStoreMagic[] = "ADAMZ_SESSION_V1";
constexpr std::size_t kMaxStoreBytes = 4096;

Error MakeError(ErrorCode code, const std::string& message) {
    return {code, message, "session-state-store", false, false};
}

bool IsSafeId(const std::string& id) {
    if (id.empty() || id.size() > 64 || id == "." || id == "..") return false;
    return std::all_of(id.begin(), id.end(), [](unsigned char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
               (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.';
    });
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
    char buf[512];
    while (out.size() < size) {
        const std::size_t chunk = std::min(sizeof(buf), size - out.size());
        const ssize_t n = read(fd, buf, chunk);
        if (n < 0) { if (errno == EINTR) continue; return false; }
        if (n == 0) return false;
        out.append(buf, static_cast<std::size_t>(n));
    }
    return true;
}

}  // namespace

bool WasPreviousSessionUnclean(const std::optional<PersistedSessionMarker>& marker) noexcept {
    return marker.has_value() && marker->state != RecoverySessionState::kCleanShutdown;
}

PosixSessionStateStore::PosixSessionStateStore(std::string path) : path_(std::move(path)) {}

Result<std::optional<PersistedSessionMarker>> PosixSessionStateStore::Load() const {
    if (path_.empty()) {
        return Result<std::optional<PersistedSessionMarker>>::Failure(
            MakeError(ErrorCode::kInvalidArgument, "Session store path empty"));
    }
    const int fd = open(path_.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0) {
        if (errno == ENOENT) {
            return Result<std::optional<PersistedSessionMarker>>::Success(std::nullopt);
        }
        return Result<std::optional<PersistedSessionMarker>>::Failure(
            MakeError(ErrorCode::kIoFailure, "Failed to open session marker"));
    }
    struct stat st {};
    const bool safe = fstat(fd, &st) == 0 && S_ISREG(st.st_mode) &&
                      st.st_nlink == 1 && (st.st_mode & (S_IRWXG | S_IRWXO)) == 0 &&
                      st.st_size > 0 && static_cast<std::uint64_t>(st.st_size) <= kMaxStoreBytes;
    std::string data;
    const bool ok = safe && ReadAll(fd, data, static_cast<std::size_t>(st.st_size));
    close(fd);
    if (!ok) {
        return Result<std::optional<PersistedSessionMarker>>::Failure(
            MakeError(ErrorCode::kIntegrityFailure, "Session marker safety/read failure"));
    }
    const auto nl = data.find('\n');
    if (nl == std::string::npos) {
        return Result<std::optional<PersistedSessionMarker>>::Failure(
            MakeError(ErrorCode::kIntegrityFailure, "Missing session marker header"));
    }
    std::istringstream header(data.substr(0, nl));
    header.imbue(std::locale::classic());
    std::string magic, sum;
    std::size_t len = 0;
    if (!(header >> magic >> len >> sum) || magic != kStoreMagic || sum.size() != 16) {
        return Result<std::optional<PersistedSessionMarker>>::Failure(
            MakeError(ErrorCode::kIntegrityFailure, "Malformed session header"));
    }
    const std::string payload = data.substr(nl + 1);
    if (payload.size() != len || ToHex64(Fnv1a64(payload)) != sum) {
        return Result<std::optional<PersistedSessionMarker>>::Failure(
            MakeError(ErrorCode::kIntegrityFailure, "Session marker checksum mismatch"));
    }
    std::istringstream in(payload);
    in.imbue(std::locale::classic());
    PersistedSessionMarker m;
    int state_int = -1;
    if (!(in >> std::quoted(m.session_id) >> state_int >>
          m.started_at_unix_seconds >> m.ended_at_unix_seconds) ||
        !IsSafeId(m.session_id) || state_int < 0 || state_int > 3 ||
        m.started_at_unix_seconds == 0) {
        return Result<std::optional<PersistedSessionMarker>>::Failure(
            MakeError(ErrorCode::kIntegrityFailure, "Malformed session marker payload"));
    }
    in >> std::ws;
    if (!in.eof()) {
        return Result<std::optional<PersistedSessionMarker>>::Failure(
            MakeError(ErrorCode::kIntegrityFailure, "Trailing session marker bytes"));
    }
    m.state = static_cast<RecoverySessionState>(state_int);
    return Result<std::optional<PersistedSessionMarker>>::Success(m);
}

Result<bool> PosixSessionStateStore::Save(const PersistedSessionMarker& m) const {
    if (path_.empty() || !IsSafeId(m.session_id) || m.started_at_unix_seconds == 0) {
        return Result<bool>::Failure(
            MakeError(ErrorCode::kInvalidArgument, "Invalid session marker"));
    }
    std::ostringstream body;
    body.imbue(std::locale::classic());
    body << std::quoted(m.session_id) << ' ' << static_cast<int>(m.state) << ' '
         << m.started_at_unix_seconds << ' ' << m.ended_at_unix_seconds << '\n';
    const std::string payload = body.str();
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << kStoreMagic << ' ' << payload.size() << ' ' << ToHex64(Fnv1a64(payload)) << '\n'
        << payload;
    const std::string data = out.str();

    std::string tmpl = path_ + ".tmp.XXXXXX";
    std::vector<char> temp_path(tmpl.begin(), tmpl.end());
    temp_path.push_back('\0');
    const int fd = mkstemp(temp_path.data());
    if (fd < 0) {
        return Result<bool>::Failure(MakeError(ErrorCode::kIoFailure, "Failed to create temp marker"));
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
        return Result<bool>::Failure(MakeError(ErrorCode::kIoFailure, "Failed to commit marker"));
    }
    return Result<bool>::Success(true);
}

}  // namespace adamz::core
