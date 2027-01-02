#include "adamz/ui/notification_center.h"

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

namespace adamz::ui {
namespace {

constexpr char kStoreMagic[] = "ADAMZ_NOTIFICATIONS_V1";
constexpr std::size_t kMaxStoreBytes = 192 * 1024;

core::Error MakeError(core::ErrorCode code, const std::string& message) {
    return {code, message, "notification-center", false, false};
}

bool IsSafeSource(const std::string& s) {
    if (s.empty() || s.size() > 48) return false;
    return std::all_of(s.begin(), s.end(), [](unsigned char c) {
        return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
               c == '.' || c == '_' || c == '-';
    });
}

bool IsPrintable(const std::string& s, std::size_t max_len) {
    if (s.size() > max_len) return false;
    return std::all_of(s.begin(), s.end(), [](unsigned char c) {
        return c >= 0x20 && c <= 0x7e;
    });
}

std::uint64_t Fnv1a64(const std::string& data) {
    std::uint64_t h = 14695981039346656037ULL;
    for (unsigned char c : data) {
        h ^= static_cast<std::uint64_t>(c);
        h *= 1099511628211ULL;
    }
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
    if (slash == 0) return "/";
    return path.substr(0, slash);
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

std::string Serialize(const std::vector<NotificationItem>& items) {
    std::ostringstream body;
    body.imbue(std::locale::classic());
    body << items.size() << '\n';
    for (const auto& it : items) {
        body << it.id << ' ' << it.timestamp_unix_seconds << ' '
             << static_cast<int>(it.severity) << ' '
             << (it.read ? 1 : 0) << ' ' << (it.dismissed ? 1 : 0) << ' '
             << std::quoted(it.source) << ' ' << std::quoted(it.title) << ' '
             << std::quoted(it.message) << '\n';
    }
    const std::string payload = body.str();
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << kStoreMagic << ' ' << payload.size() << ' ' << ToHex64(Fnv1a64(payload)) << '\n'
        << payload;
    return out.str();
}

core::Result<std::vector<NotificationItem>> Deserialize(const std::string& data) {
    const auto nl = data.find('\n');
    if (nl == std::string::npos) {
        return core::Result<std::vector<NotificationItem>>::Failure(
            MakeError(core::ErrorCode::kIntegrityFailure, "Missing notification header"));
    }
    std::istringstream header(data.substr(0, nl));
    header.imbue(std::locale::classic());
    std::string magic, sum;
    std::size_t len = 0;
    if (!(header >> magic >> len >> sum) || magic != kStoreMagic || sum.size() != 16) {
        return core::Result<std::vector<NotificationItem>>::Failure(
            MakeError(core::ErrorCode::kIntegrityFailure, "Malformed notification header"));
    }
    const std::string payload = data.substr(nl + 1);
    if (payload.size() != len || ToHex64(Fnv1a64(payload)) != sum) {
        return core::Result<std::vector<NotificationItem>>::Failure(
            MakeError(core::ErrorCode::kIntegrityFailure, "Notification checksum mismatch"));
    }
    std::istringstream in(payload);
    in.imbue(std::locale::classic());
    std::size_t count = 0;
    if (!(in >> count) || count > kMaxNotifications) {
        return core::Result<std::vector<NotificationItem>>::Failure(
            MakeError(core::ErrorCode::kIntegrityFailure, "Invalid notification count"));
    }
    std::vector<NotificationItem> out;
    out.reserve(count);
    std::uint64_t prev_id = 0;
    for (std::size_t i = 0; i < count; ++i) {
        NotificationItem item;
        int sev = -1, r = 0, d = 0;
        if (!(in >> item.id >> item.timestamp_unix_seconds >> sev >> r >> d >>
              std::quoted(item.source) >> std::quoted(item.title) >>
              std::quoted(item.message)) ||
            item.id <= prev_id || item.timestamp_unix_seconds == 0 ||
            sev < 0 || sev > 3 || (r != 0 && r != 1) || (d != 0 && d != 1) ||
            !IsSafeSource(item.source) || item.title.empty() || !IsPrintable(item.title, 96) ||
            !IsPrintable(item.message, 256)) {
            return core::Result<std::vector<NotificationItem>>::Failure(
                MakeError(core::ErrorCode::kIntegrityFailure, "Malformed notification record"));
        }
        item.severity = static_cast<NotificationSeverity>(sev);
        item.read = (r == 1);
        item.dismissed = (d == 1);
        prev_id = item.id;
        out.push_back(std::move(item));
    }
    in >> std::ws;
    if (!in.eof()) {
        return core::Result<std::vector<NotificationItem>>::Failure(
            MakeError(core::ErrorCode::kIntegrityFailure, "Trailing notification bytes"));
    }
    return core::Result<std::vector<NotificationItem>>::Success(std::move(out));
}

}  // namespace

const char* NotificationSeverityToString(NotificationSeverity severity) noexcept {
    switch (severity) {
        case NotificationSeverity::kInfo: return "info";
        case NotificationSeverity::kSuccess: return "success";
        case NotificationSeverity::kWarning: return "warning";
        case NotificationSeverity::kError: return "error";
    }
    return "unknown";
}

NotificationCenter::NotificationCenter(std::size_t max_items, INotificationStore* store)
    : max_items_(std::clamp<std::size_t>(max_items, 1, kMaxNotifications)),
      store_(store) {}

core::Result<bool> NotificationCenter::Initialize() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!store_) return core::Result<bool>::Success(true);
    auto loaded = store_->Load();
    if (!loaded.ok()) return core::Result<bool>::Failure(loaded.error());
    auto items = std::move(loaded.value());
    std::uint64_t max_id = 0;
    for (const auto& it : items) max_id = std::max(max_id, it.id);
    if (items.size() > max_items_) {
        items.erase(items.begin(),
                    items.begin() + static_cast<std::ptrdiff_t>(items.size() - max_items_));
    }
    next_id_ = max_id + 1;
    items_ = std::move(items);
    return core::Result<bool>::Success(true);
}

core::Result<NotificationItem> NotificationCenter::Post(NotificationSeverity severity,
                                                        const std::string& source,
                                                        const std::string& title,
                                                        const std::string& message,
                                                        std::uint64_t timestamp_unix_seconds) {
    if (!IsSafeSource(source) || title.empty() || !IsPrintable(title, 96) ||
        !IsPrintable(message, 256) || timestamp_unix_seconds == 0) {
        return core::Result<NotificationItem>::Failure(
            MakeError(core::ErrorCode::kInvalidArgument, "Invalid notification fields"));
    }
    std::lock_guard<std::mutex> lock(mutex_);
    NotificationItem item{next_id_, timestamp_unix_seconds, severity, source, title, message, false, false};
    auto updated = items_;
    updated.push_back(item);
    if (updated.size() > max_items_) {
        updated.erase(updated.begin(),
                      updated.begin() + static_cast<std::ptrdiff_t>(updated.size() - max_items_));
    }
    if (store_) {
        auto saved = store_->Save(updated);
        if (!saved.ok()) return core::Result<NotificationItem>::Failure(saved.error());
    }
    items_ = std::move(updated);
    ++next_id_;
    return core::Result<NotificationItem>::Success(item);
}

core::Result<bool> NotificationCenter::MarkRead(std::uint64_t id) {
    std::lock_guard<std::mutex> lock(mutex_);
    auto updated = items_;
    auto it = std::find_if(updated.begin(), updated.end(),
                           [id](const NotificationItem& n) { return n.id == id; });
    if (it == updated.end()) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kTargetNotFound, "Notification not found"));
    }
    it->read = true;
    if (store_) {
        auto saved = store_->Save(updated);
        if (!saved.ok()) return saved;
    }
    items_ = std::move(updated);
    return core::Result<bool>::Success(true);
}

core::Result<bool> NotificationCenter::Dismiss(std::uint64_t id) {
    std::lock_guard<std::mutex> lock(mutex_);
    auto updated = items_;
    auto it = std::find_if(updated.begin(), updated.end(),
                           [id](const NotificationItem& n) { return n.id == id; });
    if (it == updated.end()) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kTargetNotFound, "Notification not found"));
    }
    it->read = true;
    it->dismissed = true;
    if (store_) {
        auto saved = store_->Save(updated);
        if (!saved.ok()) return saved;
    }
    items_ = std::move(updated);
    return core::Result<bool>::Success(true);
}

std::vector<NotificationItem> NotificationCenter::List(
    bool include_dismissed,
    std::optional<NotificationSeverity> severity) const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<NotificationItem> out;
    for (auto it = items_.rbegin(); it != items_.rend(); ++it) {
        if (!include_dismissed && it->dismissed) continue;
        if (severity && it->severity != *severity) continue;
        out.push_back(*it);
    }
    return out;
}

std::size_t NotificationCenter::UnreadCount() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return static_cast<std::size_t>(std::count_if(
        items_.begin(), items_.end(),
        [](const NotificationItem& n) { return !n.read && !n.dismissed; }));
}

core::Result<bool> NotificationCenter::ClearDismissed() {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<NotificationItem> updated;
    for (const auto& it : items_) {
        if (!it.dismissed) updated.push_back(it);
    }
    if (store_) {
        auto saved = store_->Save(updated);
        if (!saved.ok()) return saved;
    }
    items_ = std::move(updated);
    return core::Result<bool>::Success(true);
}

PosixNotificationStore::PosixNotificationStore(std::string path) : path_(std::move(path)) {}

core::Result<std::vector<NotificationItem>> PosixNotificationStore::Load() {
    if (path_.empty()) {
        return core::Result<std::vector<NotificationItem>>::Failure(
            MakeError(core::ErrorCode::kInvalidArgument, "Notification store path empty"));
    }
    const int fd = open(path_.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0) {
        if (errno == ENOENT) return core::Result<std::vector<NotificationItem>>::Success({});
        return core::Result<std::vector<NotificationItem>>::Failure(
            MakeError(core::ErrorCode::kIoFailure, "Failed to open notification store"));
    }
    struct stat st {};
    const bool safe = fstat(fd, &st) == 0 && S_ISREG(st.st_mode) &&
                      st.st_nlink == 1 && (st.st_mode & (S_IRWXG | S_IRWXO)) == 0 &&
                      st.st_size > 0 && static_cast<std::uint64_t>(st.st_size) <= kMaxStoreBytes;
    std::string data;
    const bool ok = safe && ReadAll(fd, data, static_cast<std::size_t>(st.st_size));
    close(fd);
    if (!ok) {
        return core::Result<std::vector<NotificationItem>>::Failure(
            MakeError(core::ErrorCode::kIntegrityFailure, "Notification store safety/read failure"));
    }
    return Deserialize(data);
}

core::Result<bool> PosixNotificationStore::Save(const std::vector<NotificationItem>& items) {
    if (path_.empty() || items.size() > kMaxNotifications) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kInvalidArgument, "Invalid notification save request"));
    }
    const std::string data = Serialize(items);
    if (data.empty() || data.size() > kMaxStoreBytes) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kStorageFull, "Notification store exceeds limit"));
    }
    std::string tmpl = path_ + ".tmp.XXXXXX";
    std::vector<char> temp_path(tmpl.begin(), tmpl.end());
    temp_path.push_back('\0');
    const int fd = mkstemp(temp_path.data());
    if (fd < 0) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kIoFailure, "Failed to create temp notification file"));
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
            MakeError(core::ErrorCode::kIoFailure, "Failed to commit notification store"));
    }
    return core::Result<bool>::Success(true);
}

}  // namespace adamz::ui
