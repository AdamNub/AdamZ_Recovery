#include "adamz/backup/backup_metadata_manager.h"

#include <algorithm>
#include <cctype>
#include <set>

namespace adamz::backup {
namespace {

core::Error MakeError(core::ErrorCode code, const std::string& message) {
    return {code, message, "backup-metadata-manager", false, false};
}

bool IsSafeToken(const std::string& s, std::size_t max_len, bool allow_slash = false) {
    if (s.empty() || s.size() > max_len || s == "." || s == "..") return false;
    return std::all_of(s.begin(), s.end(), [allow_slash](unsigned char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
               (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.' ||
               (allow_slash && c == '/');
    });
}

bool IsHexDigest(const std::string& s) {
    return s.size() == 64 &&
           std::all_of(s.begin(), s.end(), [](unsigned char c) {
               return std::isxdigit(c) != 0;
           });
}

bool IsPrintable(const std::string& s, std::size_t max_len) {
    if (s.size() > max_len) return false;
    return std::all_of(s.begin(), s.end(), [](unsigned char c) {
        return c >= 0x20 && c <= 0x7e;
    });
}

}  // namespace

core::Result<bool> ValidateBackupManifestRecord(const BackupManifestRecord& r) {
    if (!IsSafeToken(r.backup_id, 64)) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kInvalidArgument, "Backup ID is invalid"));
    }
    if (r.created_at_unix_seconds == 0 || r.total_bytes == 0) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kInvalidArgument, "Timestamp and size must be nonzero"));
    }
    if (!IsSafeToken(r.hardware_id, 96, true)) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kInvalidArgument, "Hardware ID is invalid"));
    }
    if (r.destination_reference.empty() || r.destination_reference.size() > 256) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kInvalidArgument, "Destination reference is invalid"));
    }
    if (!IsHexDigest(r.sha256)) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kInvalidArgument, "Manifest SHA-256 digest is invalid"));
    }
    if (r.partitions.empty() || r.partitions.size() > 64) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kInvalidArgument, "Partition list size out of bounds"));
    }
    std::set<std::string> seen;
    for (const auto& p : r.partitions) {
        if (!IsSafeToken(p, 64) || !seen.insert(p).second) {
            return core::Result<bool>::Failure(
                MakeError(core::ErrorCode::kInvalidArgument, "Invalid or duplicate partition"));
        }
    }
    if (!IsPrintable(r.note, 160)) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kInvalidArgument, "Note contains invalid characters"));
    }
    return core::Result<bool>::Success(true);
}

BackupMetadataManager::BackupMetadataManager(std::size_t max_records)
    : max_records_(std::clamp<std::size_t>(max_records, 1, kMaxIndexedBackups)) {}

core::Result<bool> BackupMetadataManager::Register(BackupManifestRecord record) {
    auto valid = ValidateBackupManifestRecord(record);
    if (!valid.ok()) return valid;

    std::lock_guard<std::mutex> lock(mutex_);
    const auto dup = std::find_if(records_.begin(), records_.end(),
                                  [&record](const BackupManifestRecord& item) {
                                      return item.backup_id == record.backup_id;
                                  });
    if (dup != records_.end()) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kPreconditionFailed, "Duplicate backup ID"));
    }
    if (records_.size() >= max_records_) {
        records_.erase(records_.begin());
    }
    records_.push_back(std::move(record));
    return core::Result<bool>::Success(true);
}

core::Result<BackupManifestRecord> BackupMetadataManager::Get(
    const std::string& backup_id) const {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto it = std::find_if(records_.begin(), records_.end(),
                                 [&backup_id](const BackupManifestRecord& item) {
                                     return item.backup_id == backup_id;
                                 });
    if (it == records_.end()) {
        return core::Result<BackupManifestRecord>::Failure(
            MakeError(core::ErrorCode::kTargetNotFound, "Backup metadata not found"));
    }
    return core::Result<BackupManifestRecord>::Success(*it);
}

core::Result<bool> BackupMetadataManager::Remove(const std::string& backup_id) {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto it = std::find_if(records_.begin(), records_.end(),
                                 [&backup_id](const BackupManifestRecord& item) {
                                     return item.backup_id == backup_id;
                                 });
    if (it == records_.end()) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kTargetNotFound, "Backup metadata not found"));
    }
    records_.erase(it);
    return core::Result<bool>::Success(true);
}

core::Result<bool> BackupMetadataManager::MarkIntegrityVerified(
    const std::string& backup_id,
    bool verified) {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto it = std::find_if(records_.begin(), records_.end(),
                                 [&backup_id](const BackupManifestRecord& item) {
                                     return item.backup_id == backup_id;
                                 });
    if (it == records_.end()) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kTargetNotFound, "Backup metadata not found"));
    }
    it->integrity_verified = verified;
    return core::Result<bool>::Success(true);
}

core::Result<std::vector<BackupManifestRecord>> BackupMetadataManager::Query(
    const BackupMetadataFilter& filter) const {
    if (filter.limit == 0 || filter.limit > kMaxIndexedBackups) {
        return core::Result<std::vector<BackupManifestRecord>>::Failure(
            MakeError(core::ErrorCode::kInvalidArgument, "Query limit out of bounds"));
    }
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<BackupManifestRecord> out;
    for (const auto& item : records_) {
        if (filter.hardware_id && item.hardware_id != *filter.hardware_id) continue;
        if (filter.integrity_verified &&
            item.integrity_verified != *filter.integrity_verified) continue;
        out.push_back(item);
    }
    std::sort(out.begin(), out.end(),
              [&filter](const BackupManifestRecord& a, const BackupManifestRecord& b) {
                  if (a.created_at_unix_seconds != b.created_at_unix_seconds) {
                      return filter.newest_first
                                 ? (a.created_at_unix_seconds > b.created_at_unix_seconds)
                                 : (a.created_at_unix_seconds < b.created_at_unix_seconds);
                  }
                  return a.backup_id < b.backup_id;
              });
    if (out.size() > filter.limit) out.resize(filter.limit);
    return core::Result<std::vector<BackupManifestRecord>>::Success(std::move(out));
}

std::size_t BackupMetadataManager::Size() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return records_.size();
}

}  // namespace adamz::backup
