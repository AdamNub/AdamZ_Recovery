#include "adamz/backup/backup_preflight.h"

#include <algorithm>
#include <limits>
#include <utility>
#include <set>

namespace adamz::backup {
namespace {
core::Error Invalid(const std::string& message) {
    return core::Error{core::ErrorCode::kInvalidArgument, message, "", false, false};
}
core::Error Denied(const std::string& message) {
    return core::Error{core::ErrorCode::kPolicyDenied, message, "", false, false};
}
bool ValidName(const std::string& value) {
    if (value.empty() || value.size() > 128) return false;
    for (unsigned char c : value) {
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.')) {
            return false;
        }
    }
    return value != "." && value != "..";
}
bool ValidDigest(const std::string& digest) {
    if (digest.size() != 64) return false;
    for (unsigned char c : digest) {
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') ||
              (c >= 'A' && c <= 'F'))) return false;
    }
    return true;
}
bool ValidUtcTimestamp(const std::string& value) {
    if (value.size() != 20 || value[4] != '-' || value[7] != '-' ||
        value[10] != 'T' || value[13] != ':' || value[16] != ':' ||
        value[19] != 'Z') return false;
    for (std::size_t i = 0; i < value.size(); ++i) {
        if (i == 4 || i == 7 || i == 10 || i == 13 || i == 16 || i == 19) continue;
        if (value[i] < '0' || value[i] > '9') return false;
    }
    const auto number = [&](std::size_t offset, std::size_t count) {
        unsigned int result = 0;
        for (std::size_t i = 0; i < count; ++i)
            result = result * 10U + static_cast<unsigned int>(value[offset + i] - '0');
        return result;
    };
    const unsigned int year = number(0, 4);
    const unsigned int month = number(5, 2);
    const unsigned int day = number(8, 2);
    const unsigned int hour = number(11, 2);
    const unsigned int minute = number(14, 2);
    const unsigned int second = number(17, 2);
    if (year == 0 || month == 0 || month > 12 || hour > 23 ||
        minute > 59 || second > 59) return false;
    constexpr unsigned int days[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    const bool leap = (year % 4 == 0 && year % 100 != 0) || year % 400 == 0;
    const unsigned int maximum_day = days[month - 1] + ((month == 2 && leap) ? 1U : 0U);
    return day >= 1 && day <= maximum_day;
}
bool ValidDevice(const BackupDeviceSnapshot& device) {
    return device.identity.verified && !device.identity.hardware_id.empty() &&
           device.identity.hardware_id.size() <= 256 &&
           device.catalog_generation != 0 && !device.partitions.empty();
}
}  // namespace

core::Result<BackupPreflightResult> BackupPreflightValidator::ValidateCreate(
    const BackupDeviceSnapshot& device, const BackupPlan& plan) const {
    if (!ValidDevice(device)) {
        return core::Result<BackupPreflightResult>::Failure(
            Denied("Backup requires a verified device identity and current partition catalog."));
    }
    if (plan.destination_reference.empty() || plan.destination_reference.size() > 1024) {
        return core::Result<BackupPreflightResult>::Failure(
            Invalid("A bounded opaque backup destination reference is required."));
    }
    if (plan.logical_partitions.empty() || plan.logical_partitions.size() > 256) {
        return core::Result<BackupPreflightResult>::Failure(
            Invalid("Select between 1 and 256 partitions for backup."));
    }
    if (plan.encrypt) {
        return core::Result<BackupPreflightResult>::Failure(
            Denied("Encrypted backup is unavailable until the Vault cryptographic format is reviewed and implemented."));
    }

    std::set<std::string> available;
    for (const auto& partition : device.partitions) {
        if (!ValidName(partition.logical_name) || partition.size_bytes == 0 ||
            !available.insert(partition.logical_name).second) {
            return core::Result<BackupPreflightResult>::Failure(
                Denied("The current partition catalog is invalid or ambiguous."));
        }
    }

    BackupPreflightResult result;
    result.hardware_id = device.identity.hardware_id;
    result.catalog_generation = device.catalog_generation;
    for (const auto& name : plan.logical_partitions) {
        if (!ValidName(name) || !available.count(name)) {
            return core::Result<BackupPreflightResult>::Failure(
                Invalid("Backup selection contains an invalid or unknown logical partition."));
        }
        if (std::find(result.selected_partitions.begin(),
                      result.selected_partitions.end(), name) !=
            result.selected_partitions.end()) {
            return core::Result<BackupPreflightResult>::Failure(
                Invalid("Backup selection contains a duplicate partition."));
        }
        const auto it = std::find_if(device.partitions.begin(), device.partitions.end(),
            [&](const recovery::PartitionInfo& p) { return p.logical_name == name; });
        if (it == device.partitions.end() ||
            result.expected_bytes > std::numeric_limits<std::uint64_t>::max() - it->size_bytes) {
            return core::Result<BackupPreflightResult>::Failure(
                Invalid("Backup size calculation is invalid or overflows."));
        }
        result.expected_bytes += it->size_bytes;
        result.selected_partitions.push_back(name);
    }
    return core::Result<BackupPreflightResult>::Success(std::move(result));
}

core::Result<RestorePreflightResult> BackupPreflightValidator::ValidateRestore(
    const BackupDeviceSnapshot& device, const BackupManifest& manifest,
    const std::vector<std::string>& selected_partitions,
    bool integrity_verified) const {
    if (!ValidDevice(device)) {
        return core::Result<RestorePreflightResult>::Failure(
            Denied("Restore requires a verified device identity and current partition catalog."));
    }
    if (manifest.format_version != 1 || manifest.device_identity.empty() ||
        manifest.device_identity != device.identity.hardware_id ||
        !ValidUtcTimestamp(manifest.created_at_utc) || manifest.items.empty() ||
        manifest.items.size() > 256) {
        return core::Result<RestorePreflightResult>::Failure(
            Denied("Backup manifest version, identity, timestamp, or item count is invalid."));
    }
    if (manifest.encrypted || !manifest.crypto_profile.empty()) {
        return core::Result<RestorePreflightResult>::Failure(
            Denied("This restore path does not support encrypted manifests until Vault is implemented."));
    }
    std::set<std::string> current_names;
    for (const auto& partition : device.partitions) {
        if (!ValidName(partition.logical_name) || partition.size_bytes == 0 ||
            !current_names.insert(partition.logical_name).second) {
            return core::Result<RestorePreflightResult>::Failure(
                Denied("The current partition catalog is invalid or ambiguous."));
        }
    }

    if (selected_partitions.empty() || selected_partitions.size() > manifest.items.size()) {
        return core::Result<RestorePreflightResult>::Failure(
            Invalid("Restore selection must contain at least one manifest item."));
    }

    std::set<std::string> manifest_names;
    for (const auto& item : manifest.items) {
        if (!ValidName(item.logical_partition) || item.size_bytes == 0 ||
            !ValidDigest(item.content_digest) ||
            !manifest_names.insert(item.logical_partition).second) {
            return core::Result<RestorePreflightResult>::Failure(
                core::Error{core::ErrorCode::kIntegrityFailure,
                            "Backup manifest contains an invalid, duplicate, or incomplete item.",
                            "", false, false});
        }
    }

    RestorePreflightResult result;
    result.hardware_id = device.identity.hardware_id;
    result.catalog_generation = device.catalog_generation;
    result.integrity_verified = integrity_verified;
    std::set<std::string> selected;
    for (const auto& name : selected_partitions) {
        if (!ValidName(name) || !selected.insert(name).second) {
            return core::Result<RestorePreflightResult>::Failure(
                Invalid("Restore selection contains an invalid or duplicate partition."));
        }
        const auto item = std::find_if(manifest.items.begin(), manifest.items.end(),
            [&](const BackupItem& candidate) { return candidate.logical_partition == name; });
        const auto current = std::find_if(device.partitions.begin(), device.partitions.end(),
            [&](const recovery::PartitionInfo& candidate) { return candidate.logical_name == name; });
        if (item == manifest.items.end() || current == device.partitions.end() ||
            current->size_bytes != item->size_bytes) {
            return core::Result<RestorePreflightResult>::Failure(
                Denied("Restore target is missing or its size differs from the verified backup."));
        }
        if (result.expected_bytes > std::numeric_limits<std::uint64_t>::max() - item->size_bytes) {
            return core::Result<RestorePreflightResult>::Failure(
                Invalid("Restore size calculation overflows."));
        }
        result.expected_bytes += item->size_bytes;
        result.selected_partitions.push_back(name);
    }
    return core::Result<RestorePreflightResult>::Success(std::move(result));
}

}  // namespace adamz::backup
