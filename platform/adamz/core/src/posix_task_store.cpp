#include "adamz/core/posix_task_store.h"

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

namespace adamz::core {
namespace {

constexpr char kStoreMagic[] = "ADAMZ_TASKS_V1";
constexpr std::size_t kMaxStoreBytes = 128 * 1024;

Error MakeError(ErrorCode code, const std::string& message) {
    return {code, message, "task-store", false, false};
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

}  // namespace

PosixTaskStore::PosixTaskStore(std::string path) : path_(std::move(path)) {}

Result<std::vector<ManagedTask>> PosixTaskStore::Load() const {
    if (path_.empty()) {
        return Result<std::vector<ManagedTask>>::Failure(
            MakeError(ErrorCode::kInvalidArgument, "Task store path empty"));
    }
    const int fd = open(path_.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0) {
        if (errno == ENOENT) return Result<std::vector<ManagedTask>>::Success({});
        return Result<std::vector<ManagedTask>>::Failure(
            MakeError(ErrorCode::kIoFailure, "Failed to open task store"));
    }
    struct stat st {};
    const bool safe = fstat(fd, &st) == 0 && S_ISREG(st.st_mode) &&
                      st.st_nlink == 1 && (st.st_mode & (S_IRWXG | S_IRWXO)) == 0 &&
                      st.st_size > 0 && static_cast<std::uint64_t>(st.st_size) <= kMaxStoreBytes;
    std::string data;
    const bool ok = safe && ReadAll(fd, data, static_cast<std::size_t>(st.st_size));
    close(fd);
    if (!ok) {
        return Result<std::vector<ManagedTask>>::Failure(
            MakeError(ErrorCode::kIntegrityFailure, "Task store safety/read failure"));
    }
    const auto nl = data.find('\n');
    if (nl == std::string::npos) {
        return Result<std::vector<ManagedTask>>::Failure(
            MakeError(ErrorCode::kIntegrityFailure, "Missing task store header"));
    }
    std::istringstream header(data.substr(0, nl));
    header.imbue(std::locale::classic());
    std::string magic, sum;
    std::size_t len = 0;
    if (!(header >> magic >> len >> sum) || magic != kStoreMagic || sum.size() != 16) {
        return Result<std::vector<ManagedTask>>::Failure(
            MakeError(ErrorCode::kIntegrityFailure, "Malformed task store header"));
    }
    const std::string payload = data.substr(nl + 1);
    if (payload.size() != len || ToHex64(Fnv1a64(payload)) != sum) {
        return Result<std::vector<ManagedTask>>::Failure(
            MakeError(ErrorCode::kIntegrityFailure, "Task store checksum mismatch"));
    }
    std::istringstream in(payload);
    in.imbue(std::locale::classic());
    std::size_t count = 0;
    if (!(in >> count) || count > kMaxManagedTasks) {
        return Result<std::vector<ManagedTask>>::Failure(
            MakeError(ErrorCode::kIntegrityFailure, "Invalid task count"));
    }
    std::vector<ManagedTask> out;
    out.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        ManagedTask t;
        int state = -1, cancel = 0;
        if (!(in >> t.task_id >> std::quoted(t.kind) >> std::quoted(t.label) >>
              state >> t.progress_percent >> cancel >> std::quoted(t.error_message) >>
              t.created_at_unix_seconds >> t.updated_at_unix_seconds) ||
            t.task_id == 0 || state < 0 || state > 5 ||
            t.progress_percent < -1 || t.progress_percent > 100 ||
            (cancel != 0 && cancel != 1)) {
            return Result<std::vector<ManagedTask>>::Failure(
                MakeError(ErrorCode::kIntegrityFailure, "Malformed task record"));
        }
        t.state = static_cast<TaskState>(state);
        t.cancel_requested = (cancel == 1);
        out.push_back(std::move(t));
    }
    in >> std::ws;
    if (!in.eof()) {
        return Result<std::vector<ManagedTask>>::Failure(
            MakeError(ErrorCode::kIntegrityFailure, "Trailing task bytes"));
    }
    return Result<std::vector<ManagedTask>>::Success(std::move(out));
}

Result<bool> PosixTaskStore::Save(const std::vector<ManagedTask>& tasks) const {
    if (path_.empty() || tasks.size() > kMaxManagedTasks) {
        return Result<bool>::Failure(MakeError(ErrorCode::kInvalidArgument, "Invalid task save"));
    }
    std::ostringstream body;
    body.imbue(std::locale::classic());
    body << tasks.size() << '\n';
    for (const auto& t : tasks) {
        body << t.task_id << ' ' << std::quoted(t.kind) << ' ' << std::quoted(t.label) << ' '
             << static_cast<int>(t.state) << ' ' << t.progress_percent << ' '
             << (t.cancel_requested ? 1 : 0) << ' ' << std::quoted(t.error_message) << ' '
             << t.created_at_unix_seconds << ' ' << t.updated_at_unix_seconds << '\n';
    }
    const std::string payload = body.str();
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << kStoreMagic << ' ' << payload.size() << ' ' << ToHex64(Fnv1a64(payload)) << '\n'
        << payload;
    const std::string data = out.str();
    if (data.size() > kMaxStoreBytes) {
        return Result<bool>::Failure(MakeError(ErrorCode::kStorageFull, "Task store too large"));
    }
    std::string tmpl = path_ + ".tmp.XXXXXX";
    std::vector<char> temp_path(tmpl.begin(), tmpl.end());
    temp_path.push_back('\0');
    const int fd = mkstemp(temp_path.data());
    if (fd < 0) return Result<bool>::Failure(MakeError(ErrorCode::kIoFailure, "mkstemp failed"));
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
        return Result<bool>::Failure(MakeError(ErrorCode::kIoFailure, "Failed to commit tasks"));
    }
    return Result<bool>::Success(true);
}

}  // namespace adamz::core
