#include "adamz/customization/settings_manager.h"

#include <algorithm>
#include <cctype>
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

namespace adamz::customization {
namespace {

constexpr char kStoreMagic[] = "ADAMZ_SETTINGS_V1";
constexpr std::size_t kMaxStoreBytes = 8192;

core::Error MakeError(core::ErrorCode code, const std::string& message) {
    return {code, message, "settings-manager", false, false};
}

bool IsSafeToken(const std::string& s, std::size_t max_len) {
    if (s.empty() || s.size() > max_len || s == "." || s == "..") return false;
    return std::all_of(s.begin(), s.end(), [](unsigned char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
               (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-';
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
        const ssize_t n = write(fd, data, size);
        if (n < 0) {
            if (errno == EINTR) continue;
            return false;
        }
        if (n == 0) return false;
        data += n;
        size -= static_cast<std::size_t>(n);
    }
    return true;
}

bool ReadAll(int fd, std::string& out, std::size_t size) {
    out.clear();
    out.reserve(size);
    char buf[512];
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

std::string Serialize(const RecoverySettings& s) {
    std::ostringstream body;
    body.imbue(std::locale::classic());
    body << std::quoted(s.profile_name) << ' '
         << s.brightness_percent << ' '
         << s.screen_timeout_sec << ' '
         << (s.vibration_enabled ? 1 : 0) << ' '
         << s.haptics_strength << ' '
         << s.timezone_offset_minutes << ' '
         << (s.use_24h_clock ? 1 : 0) << ' '
         << std::quoted(s.locale_tag) << ' '
         << std::quoted(s.theme_id) << ' '
         << (s.confirm_critical_actions ? 1 : 0) << ' '
         << (s.default_mount_read_only ? 1 : 0) << '\n';
    const std::string payload = body.str();
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << kStoreMagic << ' ' << payload.size() << ' ' << ToHex64(Fnv1a64(payload)) << '\n'
        << payload;
    return out.str();
}

core::Result<RecoverySettings> Deserialize(const std::string& data) {
    const auto nl = data.find('\n');
    if (nl == std::string::npos) {
        return core::Result<RecoverySettings>::Failure(
            MakeError(core::ErrorCode::kIntegrityFailure, "Missing settings header"));
    }
    std::istringstream header(data.substr(0, nl));
    header.imbue(std::locale::classic());
    std::string magic, sum;
    std::size_t len = 0;
    if (!(header >> magic >> len >> sum) || magic != kStoreMagic || sum.size() != 16) {
        return core::Result<RecoverySettings>::Failure(
            MakeError(core::ErrorCode::kIntegrityFailure, "Malformed settings header"));
    }
    header >> std::ws;
    if (!header.eof()) {
        return core::Result<RecoverySettings>::Failure(
            MakeError(core::ErrorCode::kIntegrityFailure, "Extra header tokens"));
    }
    const std::string payload = data.substr(nl + 1);
    if (payload.size() != len || ToHex64(Fnv1a64(payload)) != sum) {
        return core::Result<RecoverySettings>::Failure(
            MakeError(core::ErrorCode::kIntegrityFailure, "Settings checksum mismatch"));
    }

    std::istringstream in(payload);
    in.imbue(std::locale::classic());
    RecoverySettings s;
    int vib = 0, clock24 = 0, confirm = 0, ro = 0;
    if (!(in >> std::quoted(s.profile_name) >> s.brightness_percent >>
          s.screen_timeout_sec >> vib >> s.haptics_strength >>
          s.timezone_offset_minutes >> clock24 >> std::quoted(s.locale_tag) >>
          std::quoted(s.theme_id) >> confirm >> ro)) {
        return core::Result<RecoverySettings>::Failure(
            MakeError(core::ErrorCode::kIntegrityFailure, "Malformed settings payload"));
    }
    in >> std::ws;
    if (!in.eof() || (vib != 0 && vib != 1) || (clock24 != 0 && clock24 != 1) ||
        (confirm != 0 && confirm != 1) || (ro != 0 && ro != 1)) {
        return core::Result<RecoverySettings>::Failure(
            MakeError(core::ErrorCode::kIntegrityFailure, "Invalid settings flags or trailing bytes"));
    }
    s.vibration_enabled = (vib == 1);
    s.use_24h_clock = (clock24 == 1);
    s.confirm_critical_actions = (confirm == 1);
    s.default_mount_read_only = (ro == 1);
    auto valid = ValidateRecoverySettings(s);
    if (!valid.ok()) {
        return core::Result<RecoverySettings>::Failure(
            MakeError(core::ErrorCode::kIntegrityFailure, "Persisted settings failed validation"));
    }
    return core::Result<RecoverySettings>::Success(std::move(s));
}

}  // namespace

RecoverySettings DefaultRecoverySettings() { return RecoverySettings{}; }

core::Result<bool> ValidateRecoverySettings(const RecoverySettings& s) {
    if (!IsSafeToken(s.profile_name, 32)) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kInvalidArgument, "Profile name is invalid"));
    }
    if (s.brightness_percent < 10 || s.brightness_percent > 100) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kInvalidArgument, "Brightness must be 10..100"));
    }
    if (s.screen_timeout_sec != 0 &&
        (s.screen_timeout_sec < 15 || s.screen_timeout_sec > 3600)) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kInvalidArgument, "Screen timeout must be 0 or 15..3600"));
    }
    if (s.haptics_strength < 0 || s.haptics_strength > 3) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kInvalidArgument, "Haptics strength must be 0..3"));
    }
    if (s.timezone_offset_minutes < -720 || s.timezone_offset_minutes > 840) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kInvalidArgument, "Timezone offset out of range"));
    }
    if (!IsSafeToken(s.locale_tag, 12)) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kInvalidArgument, "Locale tag is invalid"));
    }
    if (!IsSafeToken(s.theme_id, 48)) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kInvalidArgument, "Theme ID is invalid"));
    }
    if (!s.confirm_critical_actions) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kPolicyDenied,
                      "Critical-action confirmation cannot be disabled"));
    }
    return core::Result<bool>::Success(true);
}

SettingsManager::SettingsManager(ISettingsStore* store)
    : store_(store), current_(DefaultRecoverySettings()) {}

core::Result<bool> SettingsManager::LoadOrDefault() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!store_) {
        current_ = DefaultRecoverySettings();
        return core::Result<bool>::Success(true);
    }
    auto loaded = store_->Load();
    if (!loaded.ok()) {
        current_ = DefaultRecoverySettings();
        return core::Result<bool>::Failure(loaded.error());
    }
    auto valid = ValidateRecoverySettings(loaded.value());
    if (!valid.ok()) {
        current_ = DefaultRecoverySettings();
        return valid;
    }
    current_ = loaded.value();
    return core::Result<bool>::Success(true);
}

RecoverySettings SettingsManager::Current() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return current_;
}

core::Result<bool> SettingsManager::Update(const RecoverySettings& settings) {
    auto valid = ValidateRecoverySettings(settings);
    if (!valid.ok()) return valid;

    std::lock_guard<std::mutex> lock(mutex_);
    if (store_) {
        auto saved = store_->Save(settings);
        if (!saved.ok()) return saved;
    }
    current_ = settings;
    return core::Result<bool>::Success(true);
}

core::Result<bool> SettingsManager::ResetToDefaults() {
    return Update(DefaultRecoverySettings());
}

PosixSettingsStore::PosixSettingsStore(std::string path) : path_(std::move(path)) {}

core::Result<RecoverySettings> PosixSettingsStore::Load() {
    if (path_.empty()) {
        return core::Result<RecoverySettings>::Failure(
            MakeError(core::ErrorCode::kInvalidArgument, "Settings path is empty"));
    }
    const int fd = open(path_.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0) {
        if (errno == ENOENT) {
            return core::Result<RecoverySettings>::Success(DefaultRecoverySettings());
        }
        return core::Result<RecoverySettings>::Failure(
            MakeError(core::ErrorCode::kIoFailure, "Failed to open settings file"));
    }
    struct stat st {};
    const bool safe = fstat(fd, &st) == 0 && S_ISREG(st.st_mode) &&
                      st.st_nlink == 1 && (st.st_mode & (S_IRWXG | S_IRWXO)) == 0 &&
                      st.st_size > 0 && static_cast<std::uint64_t>(st.st_size) <= kMaxStoreBytes;
    std::string data;
    const bool read_ok = safe && ReadAll(fd, data, static_cast<std::size_t>(st.st_size));
    close(fd);
    if (!read_ok) {
        return core::Result<RecoverySettings>::Failure(
            MakeError(core::ErrorCode::kIntegrityFailure, "Settings file safety/read failure"));
    }
    return Deserialize(data);
}

core::Result<bool> PosixSettingsStore::Save(const RecoverySettings& settings) {
    auto valid = ValidateRecoverySettings(settings);
    if (!valid.ok()) return valid;
    if (path_.empty()) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kInvalidArgument, "Settings path is empty"));
    }
    const std::string data = Serialize(settings);
    if (data.empty() || data.size() > kMaxStoreBytes) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kStorageFull, "Serialized settings exceed limit"));
    }

    std::string tmpl = path_ + ".tmp.XXXXXX";
    std::vector<char> temp_path(tmpl.begin(), tmpl.end());
    temp_path.push_back('\0');
    const int fd = mkstemp(temp_path.data());
    if (fd < 0) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kIoFailure, "Failed to create temporary settings file"));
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
            MakeError(core::ErrorCode::kIoFailure, "Failed to commit settings file"));
    }
    return core::Result<bool>::Success(true);
}

}  // namespace adamz::customization
