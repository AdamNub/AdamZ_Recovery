#include "adamz/install/installation_history.h"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <fcntl.h>
#include <iomanip>
#include <locale>
#include <limits>
#include <sstream>
#include <sys/stat.h>
#include <unistd.h>
#include <utility>

namespace adamz::install {
namespace {

constexpr char kStoreMagic[] = "ADAMZ_INSTALL_HISTORY_V1";
constexpr std::size_t kMaxStoreFileBytes = 256 * 1024;
constexpr std::size_t kMaxIdLength = 96;
constexpr std::size_t kMaxSlotLength = 16;
constexpr std::size_t kMaxSummaryLength = 256;

core::Error MakeError(core::ErrorCode code, const std::string& message) {
    return {code, message, "install-history", false, false};
}

bool IsHexDigest(const std::string& value) {
    return value.size() == 64 &&
           std::all_of(value.begin(), value.end(), [](unsigned char c) {
               return std::isxdigit(c) != 0;
           });
}

bool IsSafeToken(const std::string& value, std::size_t max_len, bool allow_slash) {
    if (value.empty() || value.size() > max_len) return false;
    return std::all_of(value.begin(), value.end(), [allow_slash](unsigned char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
               (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.' ||
               (allow_slash && c == '/');
    });
}

bool IsPrintableAscii(const std::string& value, std::size_t max_len) {
    if (value.size() > max_len) return false;
    return std::all_of(value.begin(), value.end(), [](unsigned char c) {
        return c >= 0x20 && c <= 0x7e;
    });
}

bool IsValidOutcomeInt(int value) {
    return value >= static_cast<int>(InstallHistoryOutcome::kSucceeded) &&
           value <= static_cast<int>(InstallHistoryOutcome::kRecoveryRequired);
}

std::string ToLowerAscii(const std::string& input) {
    std::string out = input;
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return out;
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

std::string EscapeJson(const std::string& input) {
    std::string out;
    out.reserve(input.size() + 8);
    for (unsigned char c : input) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    char buf[7];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", c);
                    out += buf;
                } else {
                    out.push_back(static_cast<char>(c));
                }
                break;
        }
    }
    return out;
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
    char buffer[1024];
    while (out.size() < size) {
        const std::size_t wanted = std::min(sizeof(buffer), size - out.size());
        const ssize_t count = read(fd, buffer, wanted);
        if (count < 0) {
            if (errno == EINTR) continue;
            return false;
        }
        if (count == 0) return false;
        out.append(buffer, static_cast<std::size_t>(count));
    }
    return true;
}

std::string SerializeEntries(const std::vector<InstallHistoryEntry>& entries) {
    std::ostringstream payload;
    payload.imbue(std::locale::classic());
    payload << entries.size() << '\n';
    for (const auto& entry : entries) {
        payload << entry.sequence << ' '
                << entry.timestamp_unix_seconds << ' '
                << static_cast<int>(entry.outcome) << ' '
                << entry.payload_bytes << ' '
                << std::quoted(entry.package_id) << ' '
                << std::quoted(entry.package_sha256) << ' '
                << std::quoted(entry.signer_key_id) << ' '
                << std::quoted(entry.target_slot) << ' '
                << std::quoted(entry.hardware_id) << ' '
                << std::quoted(entry.summary) << '\n';
    }
    const std::string body = payload.str();
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << kStoreMagic << ' ' << body.size() << ' ' << ToHex64(Fnv1a64(body)) << '\n'
        << body;
    return out.str();
}

core::Result<std::vector<InstallHistoryEntry>> DeserializeEntries(const std::string& data) {
    const auto newline = data.find('\n');
    if (newline == std::string::npos) {
        return core::Result<std::vector<InstallHistoryEntry>>::Failure(
            MakeError(core::ErrorCode::kIntegrityFailure, "Missing history header line"));
    }

    std::istringstream header(data.substr(0, newline));
    header.imbue(std::locale::classic());
    std::string magic;
    std::size_t expected_len = 0;
    std::string expected_checksum;
    if (!(header >> magic >> expected_len >> expected_checksum) ||
        magic != kStoreMagic || expected_checksum.size() != 16) {
        return core::Result<std::vector<InstallHistoryEntry>>::Failure(
            MakeError(core::ErrorCode::kIntegrityFailure, "Malformed history header"));
    }
    header >> std::ws;
    if (!header.eof()) {
        return core::Result<std::vector<InstallHistoryEntry>>::Failure(
            MakeError(core::ErrorCode::kIntegrityFailure, "Unexpected tokens in history header"));
    }

    const std::string body = data.substr(newline + 1);
    if (body.size() != expected_len || ToHex64(Fnv1a64(body)) != expected_checksum) {
        return core::Result<std::vector<InstallHistoryEntry>>::Failure(
            MakeError(core::ErrorCode::kIntegrityFailure, "History checksum or size mismatch"));
    }

    std::istringstream in(body);
    in.imbue(std::locale::classic());
    std::size_t count = 0;
    if (!(in >> count) || count > kMaxInstallHistoryEntries) {
        return core::Result<std::vector<InstallHistoryEntry>>::Failure(
            MakeError(core::ErrorCode::kIntegrityFailure, "Invalid history entry count"));
    }

    std::vector<InstallHistoryEntry> entries;
    entries.reserve(count);
    std::uint64_t previous_seq = 0;
    for (std::size_t i = 0; i < count; ++i) {
        InstallHistoryEntry entry;
        int outcome_int = -1;
        if (!(in >> entry.sequence >> entry.timestamp_unix_seconds >> outcome_int >>
              entry.payload_bytes >> std::quoted(entry.package_id) >>
              std::quoted(entry.package_sha256) >> std::quoted(entry.signer_key_id) >>
              std::quoted(entry.target_slot) >> std::quoted(entry.hardware_id) >>
              std::quoted(entry.summary))) {
            return core::Result<std::vector<InstallHistoryEntry>>::Failure(
                MakeError(core::ErrorCode::kIntegrityFailure, "Malformed history entry"));
        }
        if (!IsValidOutcomeInt(outcome_int)) {
            return core::Result<std::vector<InstallHistoryEntry>>::Failure(
                MakeError(core::ErrorCode::kIntegrityFailure, "Invalid history outcome value"));
        }
        entry.outcome = static_cast<InstallHistoryOutcome>(outcome_int);
        auto valid = ValidateInstallHistoryEntry(entry, true);
        if (!valid.ok()) {
            return core::Result<std::vector<InstallHistoryEntry>>::Failure(
                MakeError(core::ErrorCode::kIntegrityFailure,
                          "Persisted history entry failed validation"));
        }
        if (entry.sequence <= previous_seq) {
            return core::Result<std::vector<InstallHistoryEntry>>::Failure(
                MakeError(core::ErrorCode::kIntegrityFailure,
                          "History sequence numbers must be strictly increasing"));
        }
        previous_seq = entry.sequence;
        entries.push_back(std::move(entry));
    }

    in >> std::ws;
    if (!in.eof()) {
        return core::Result<std::vector<InstallHistoryEntry>>::Failure(
            MakeError(core::ErrorCode::kIntegrityFailure, "Unexpected trailing history data"));
    }
    return core::Result<std::vector<InstallHistoryEntry>>::Success(std::move(entries));
}

}  // namespace

const char* OutcomeToString(InstallHistoryOutcome outcome) noexcept {
    switch (outcome) {
        case InstallHistoryOutcome::kSucceeded: return "succeeded";
        case InstallHistoryOutcome::kFailed: return "failed";
        case InstallHistoryOutcome::kCancelled: return "cancelled";
        case InstallHistoryOutcome::kPartial: return "partial";
        case InstallHistoryOutcome::kVerificationFailed: return "verification_failed";
        case InstallHistoryOutcome::kRecoveryRequired: return "recovery_required";
    }
    return "unknown";
}

core::Result<bool> ValidateInstallHistoryEntry(const InstallHistoryEntry& entry,
                                               bool validate_sequence) {
    if (validate_sequence && entry.sequence == 0) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kInvalidArgument, "History sequence must be nonzero"));
    }
    if (entry.timestamp_unix_seconds == 0) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kInvalidArgument, "Timestamp must be nonzero"));
    }
    if (!IsSafeToken(entry.package_id, kMaxIdLength, false)) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kInvalidArgument, "Package ID is invalid"));
    }
    if (!IsHexDigest(entry.package_sha256)) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kInvalidArgument, "Package SHA-256 digest is invalid"));
    }
    if (!entry.signer_key_id.empty() && !IsSafeToken(entry.signer_key_id, kMaxIdLength, false)) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kInvalidArgument, "Signer key ID is invalid"));
    }
    if (!entry.target_slot.empty() && !IsSafeToken(entry.target_slot, kMaxSlotLength, false)) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kInvalidArgument, "Target slot is invalid"));
    }
    if (!entry.hardware_id.empty() && !IsSafeToken(entry.hardware_id, kMaxIdLength, true)) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kInvalidArgument, "Hardware ID is invalid"));
    }
    if (!IsValidOutcomeInt(static_cast<int>(entry.outcome))) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kInvalidArgument, "Outcome value is invalid"));
    }
    if (!IsPrintableAscii(entry.summary, kMaxSummaryLength)) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kInvalidArgument, "Summary contains invalid characters"));
    }
    return core::Result<bool>::Success(true);
}

core::Result<std::string> ExportInstallHistoryJson(
    const std::vector<InstallHistoryEntry>& entries,
    std::size_t max_bytes) {
    if (max_bytes == 0 || max_bytes > kMaxInstallHistoryExportBytes) {
        return core::Result<std::string>::Failure(
            MakeError(core::ErrorCode::kInvalidArgument, "Export byte limit is invalid"));
    }
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << "{\"version\":1,\"entries\":[";
    for (std::size_t i = 0; i < entries.size(); ++i) {
        auto valid = ValidateInstallHistoryEntry(entries[i], true);
        if (!valid.ok()) {
            return core::Result<std::string>::Failure(valid.error());
        }
        if (i > 0) out << ',';
        out << "{\"sequence\":" << entries[i].sequence
            << ",\"timestamp_unix_seconds\":" << entries[i].timestamp_unix_seconds
            << ",\"package_id\":\"" << EscapeJson(entries[i].package_id)
            << "\",\"package_sha256\":\"" << EscapeJson(entries[i].package_sha256)
            << "\",\"signer_key_id\":\"" << EscapeJson(entries[i].signer_key_id)
            << "\",\"target_slot\":\"" << EscapeJson(entries[i].target_slot)
            << "\",\"hardware_id\":\"" << EscapeJson(entries[i].hardware_id)
            << "\",\"payload_bytes\":" << entries[i].payload_bytes
            << ",\"outcome\":\"" << OutcomeToString(entries[i].outcome)
            << "\",\"summary\":\"" << EscapeJson(entries[i].summary) << "\"}";
        if (static_cast<std::size_t>(out.tellp()) + 2 > max_bytes) {
            return core::Result<std::string>::Failure(
                MakeError(core::ErrorCode::kStorageFull,
                          "Exported JSON exceeds configured byte limit"));
        }
    }
    out << "]}";
    std::string json = out.str();
    if (json.size() > max_bytes) {
        return core::Result<std::string>::Failure(
            MakeError(core::ErrorCode::kStorageFull,
                      "Exported JSON exceeds configured byte limit"));
    }
    return core::Result<std::string>::Success(std::move(json));
}

InstallHistoryService::InstallHistoryService(std::size_t max_entries,
                                             IInstallHistoryStore* store)
    : max_entries_(std::clamp<std::size_t>(max_entries, 1, kMaxInstallHistoryEntries)),
      store_(store) {}

core::Result<bool> InstallHistoryService::Initialize() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!store_) return core::Result<bool>::Success(true);

    auto loaded = store_->Load();
    if (!loaded.ok()) {
        return core::Result<bool>::Failure(loaded.error());
    }
    auto entries = std::move(loaded.value());
    std::uint64_t previous_seq = 0;
    for (const auto& entry : entries) {
        auto valid = ValidateInstallHistoryEntry(entry, true);
        if (!valid.ok() || entry.sequence <= previous_seq) {
            return core::Result<bool>::Failure(
                MakeError(core::ErrorCode::kIntegrityFailure,
                          "Loaded install history violates validation or ordering"));
        }
        previous_seq = entry.sequence;
    }
    if (entries.size() > max_entries_) {
        entries.erase(entries.begin(),
                      entries.begin() + static_cast<std::ptrdiff_t>(entries.size() - max_entries_));
    }
    if (previous_seq == std::numeric_limits<std::uint64_t>::max()) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kIntegrityFailure, "Install history sequence space exhausted"));
    }
    next_sequence_ = previous_seq + 1;
    entries_ = std::move(entries);
    return core::Result<bool>::Success(true);
}

core::Result<InstallHistoryEntry> InstallHistoryService::Record(InstallHistoryEntry entry) {
    auto valid = ValidateInstallHistoryEntry(entry, false);
    if (!valid.ok()) {
        return core::Result<InstallHistoryEntry>::Failure(valid.error());
    }

    std::lock_guard<std::mutex> lock(mutex_);
    if (next_sequence_ == std::numeric_limits<std::uint64_t>::max()) {
        return core::Result<InstallHistoryEntry>::Failure(
            MakeError(core::ErrorCode::kPreconditionFailed, "Install history sequence space exhausted"));
    }
    entry.sequence = next_sequence_;
    std::vector<InstallHistoryEntry> updated = entries_;
    updated.push_back(entry);
    if (updated.size() > max_entries_) {
        updated.erase(updated.begin(),
                      updated.begin() + static_cast<std::ptrdiff_t>(updated.size() - max_entries_));
    }
    if (store_) {
        auto saved = store_->Save(updated);
        if (!saved.ok()) {
            return core::Result<InstallHistoryEntry>::Failure(saved.error());
        }
    }
    entries_ = std::move(updated);
    ++next_sequence_;
    return core::Result<InstallHistoryEntry>::Success(entry);
}

core::Result<std::vector<InstallHistoryEntry>> InstallHistoryService::Query(
    const InstallHistoryQuery& query) const {
    if (query.limit == 0 || query.limit > kMaxInstallHistoryEntries) {
        return core::Result<std::vector<InstallHistoryEntry>>::Failure(
            MakeError(core::ErrorCode::kInvalidArgument, "Query limit is out of bounds"));
    }
    if (query.min_timestamp_unix_seconds && query.max_timestamp_unix_seconds &&
        *query.min_timestamp_unix_seconds > *query.max_timestamp_unix_seconds) {
        return core::Result<std::vector<InstallHistoryEntry>>::Failure(
            MakeError(core::ErrorCode::kInvalidArgument, "Query timestamp range is inverted"));
    }
    if (!IsPrintableAscii(query.text_contains, kMaxInstallHistoryQueryTextLength)) {
        return core::Result<std::vector<InstallHistoryEntry>>::Failure(
            MakeError(core::ErrorCode::kInvalidArgument, "Query text filter is invalid"));
    }

    const std::string needle = ToLowerAscii(query.text_contains);
    auto matches = [&](const InstallHistoryEntry& entry) {
        if (query.outcome && entry.outcome != *query.outcome) return false;
        if (query.package_id && entry.package_id != *query.package_id) return false;
        if (query.hardware_id && entry.hardware_id != *query.hardware_id) return false;
        if (query.target_slot && entry.target_slot != *query.target_slot) return false;
        if (query.min_timestamp_unix_seconds &&
            entry.timestamp_unix_seconds < *query.min_timestamp_unix_seconds) {
            return false;
        }
        if (query.max_timestamp_unix_seconds &&
            entry.timestamp_unix_seconds > *query.max_timestamp_unix_seconds) {
            return false;
        }
        if (!needle.empty()) {
            const bool found =
                ToLowerAscii(entry.package_id).find(needle) != std::string::npos ||
                ToLowerAscii(entry.summary).find(needle) != std::string::npos ||
                ToLowerAscii(entry.signer_key_id).find(needle) != std::string::npos;
            if (!found) return false;
        }
        return true;
    };

    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<InstallHistoryEntry> result;
    result.reserve(std::min(query.limit, entries_.size()));
    if (query.newest_first) {
        for (auto it = entries_.rbegin(); it != entries_.rend() && result.size() < query.limit; ++it) {
            if (matches(*it)) result.push_back(*it);
        }
    } else {
        for (auto it = entries_.begin(); it != entries_.end() && result.size() < query.limit; ++it) {
            if (matches(*it)) result.push_back(*it);
        }
    }
    return core::Result<std::vector<InstallHistoryEntry>>::Success(std::move(result));
}

std::optional<InstallHistoryEntry> InstallHistoryService::Latest() const {
    std::lock_guard<std::mutex> lock(mutex_);
    if (entries_.empty()) return std::nullopt;
    return entries_.back();
}

std::size_t InstallHistoryService::Size() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return entries_.size();
}

core::Result<bool> InstallHistoryService::Clear() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (store_) {
        std::vector<InstallHistoryEntry> empty;
        auto saved = store_->Save(empty);
        if (!saved.ok()) {
            return core::Result<bool>::Failure(saved.error());
        }
    }
    entries_.clear();
    return core::Result<bool>::Success(true);
}

PosixInstallHistoryStore::PosixInstallHistoryStore(std::string path)
    : path_(std::move(path)) {}

core::Result<std::vector<InstallHistoryEntry>> PosixInstallHistoryStore::Load() {
    if (path_.empty()) {
        return core::Result<std::vector<InstallHistoryEntry>>::Failure(
            MakeError(core::ErrorCode::kInvalidArgument, "History store path is empty"));
    }
    const int fd = open(path_.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0) {
        if (errno == ENOENT) {
            return core::Result<std::vector<InstallHistoryEntry>>::Success({});
        }
        return core::Result<std::vector<InstallHistoryEntry>>::Failure(
            MakeError(core::ErrorCode::kIoFailure, "Failed to open install history file"));
    }

    struct stat st {};
    const bool stat_ok = fstat(fd, &st) == 0;
    const bool safe_file =
        stat_ok && S_ISREG(st.st_mode) && st.st_uid == geteuid() && st.st_nlink == 1 &&
        (st.st_mode & (S_IRWXG | S_IRWXO)) == 0 && st.st_size > 0 &&
        static_cast<std::uint64_t>(st.st_size) <= kMaxStoreFileBytes;
    std::string data;
    const bool read_ok = safe_file && ReadAll(fd, data, static_cast<std::size_t>(st.st_size));
    close(fd);
    if (!read_ok) {
        return core::Result<std::vector<InstallHistoryEntry>>::Failure(
            MakeError(core::ErrorCode::kIntegrityFailure,
                      "Install history file failed safety or read checks"));
    }
    return DeserializeEntries(data);
}

core::Result<bool> PosixInstallHistoryStore::Save(
    const std::vector<InstallHistoryEntry>& entries) {
    if (path_.empty()) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kInvalidArgument, "History store path is empty"));
    }
    if (entries.size() > kMaxInstallHistoryEntries) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kInvalidArgument, "Too many history entries to persist"));
    }
    std::uint64_t previous_seq = 0;
    for (const auto& entry : entries) {
        auto valid = ValidateInstallHistoryEntry(entry, true);
        if (!valid.ok() || entry.sequence <= previous_seq) {
            return core::Result<bool>::Failure(
                MakeError(core::ErrorCode::kInvalidArgument,
                          "Cannot persist invalid or out-of-order history entry"));
        }
        previous_seq = entry.sequence;
    }

    const std::string data = SerializeEntries(entries);
    if (data.empty() || data.size() > kMaxStoreFileBytes) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kStorageFull, "Serialized history exceeds file limit"));
    }

    std::string tmpl = path_ + ".tmp.XXXXXX";
    std::vector<char> temp_path(tmpl.begin(), tmpl.end());
    temp_path.push_back('\0');
    const int fd = mkstemp(temp_path.data());
    if (fd < 0) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kIoFailure, "Failed to create temporary history file"));
    }
    const std::string actual_temp(temp_path.data());
    const int flags = fcntl(fd, F_GETFD);
    const bool cloexec_ok = flags >= 0 && fcntl(fd, F_SETFD, flags | FD_CLOEXEC) == 0;
    const bool write_ok = cloexec_ok && fchmod(fd, S_IRUSR | S_IWUSR) == 0 &&
                          WriteAll(fd, data.data(), data.size()) && fsync(fd) == 0;
    const bool close_ok = close(fd) == 0;
    bool committed = write_ok && close_ok && rename(actual_temp.c_str(), path_.c_str()) == 0;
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
            MakeError(core::ErrorCode::kIoFailure, "Failed to commit install history file"));
    }
    return core::Result<bool>::Success(true);
}

}  // namespace adamz::install
