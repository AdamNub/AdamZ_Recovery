#include "adamz/device/verified_catalog_backup_partition_source.h"

#include <algorithm>
#include <chrono>
#include <utility>

namespace adamz::device {
namespace {
constexpr std::uint32_t kRegionReadBytes = 4096;
constexpr std::uint32_t kMaximumBackupReadBytes = 1024U * 1024U;

core::Error Denied(const std::string& message) {
    return {core::ErrorCode::kPreconditionFailed, message,
            "verified-catalog-backup-source", false, false};
}

core::Error Invalid(const std::string& message) {
    return {core::ErrorCode::kInvalidArgument, message,
            "verified-catalog-backup-source", false, false};
}
}  // namespace

core::Result<std::vector<VerifiedPartitionMapping>>
VerifiedCatalogBackupPartitionSource::CurrentMappings(
    const PartitionCatalogSnapshot& snapshot) try {
    auto evidence = mappings_.ReadMappings(snapshot);
    if (!evidence.ok()) {
        return core::Result<std::vector<VerifiedPartitionMapping>>::Failure(evidence.error());
    }
    return verifier_.Verify(snapshot, evidence.value());
} catch (...) {
    return core::Result<std::vector<VerifiedPartitionMapping>>::Failure(
        {core::ErrorCode::kInternalError,
         "Partition mapping evidence provider threw an exception.",
         "verified-catalog-backup-source", false, false});
}

core::Result<backup::BackupDeviceSnapshot>
VerifiedCatalogBackupPartitionSource::Snapshot() try {
    auto lease = operation_gate_.TryAcquire();
    if (!lease) {
        return core::Result<backup::BackupDeviceSnapshot>::Failure(
            Denied("Partition operations are quiescing or unavailable."));
    }
    auto current = catalog_.Snapshot();
    if (!current.ok()) {
        return core::Result<backup::BackupDeviceSnapshot>::Failure(current.error());
    }
    auto mappings = CurrentMappings(current.value());
    if (!mappings.ok()) {
        return core::Result<backup::BackupDeviceSnapshot>::Failure(mappings.error());
    }

    backup::BackupDeviceSnapshot result;
    result.identity = current.value().identity;
    result.catalog_generation = current.value().generation;
    for (const auto& mapping : mappings.value()) {
        const auto partition = std::find_if(current.value().partitions.begin(),
            current.value().partitions.end(), [&](const recovery::PartitionInfo& item) {
                return item.logical_name == mapping.logical_name &&
                       item.size_bytes == mapping.size_bytes;
            });
        if (partition == current.value().partitions.end()) {
            return core::Result<backup::BackupDeviceSnapshot>::Failure(
                Denied("Verified mapping no longer matches its catalog partition."));
        }
        result.partitions.push_back(*partition);
    }
    if (result.partitions.empty()) {
        return core::Result<backup::BackupDeviceSnapshot>::Failure(
            Denied("No verified partition mappings are available for backup."));
    }
    return core::Result<backup::BackupDeviceSnapshot>::Success(std::move(result));
} catch (...) {
    return core::Result<backup::BackupDeviceSnapshot>::Failure(
        {core::ErrorCode::kInternalError,
         "Partition catalog snapshot or backup mapping operation threw an exception.",
         "verified-catalog-backup-source", false, false});
}

core::Result<std::vector<std::uint8_t>>
VerifiedCatalogBackupPartitionSource::Read(
    const std::string& logical_partition, std::uint64_t catalog_generation,
    std::uint64_t offset, std::uint32_t length) try {
    auto lease = operation_gate_.TryAcquire();
    if (!lease) {
        return core::Result<std::vector<std::uint8_t>>::Failure(
            Denied("Partition operations are quiescing or unavailable."));
    }
    if (logical_partition.empty() || logical_partition.size() > 128 ||
        length == 0 || length > kMaximumBackupReadBytes) {
        return core::Result<std::vector<std::uint8_t>>::Failure(
            Invalid("Backup read request is empty, oversized, or malformed."));
    }

    auto current = catalog_.Snapshot();
    if (!current.ok()) {
        return core::Result<std::vector<std::uint8_t>>::Failure(current.error());
    }
    if (!current.value().identity.verified ||
        current.value().generation != catalog_generation) {
        return core::Result<std::vector<std::uint8_t>>::Failure(
            Denied("Partition catalog generation changed before backup read."));
    }

    auto mappings = CurrentMappings(current.value());
    if (!mappings.ok()) {
        return core::Result<std::vector<std::uint8_t>>::Failure(mappings.error());
    }
    const auto mapping = std::find_if(mappings.value().begin(), mappings.value().end(),
        [&](const VerifiedPartitionMapping& item) {
            return item.logical_name == logical_partition &&
                   item.catalog_generation == catalog_generation;
        });
    if (mapping == mappings.value().end()) {
        return core::Result<std::vector<std::uint8_t>>::Failure(
            Denied("Selected partition has no current verified block mapping."));
    }

    if (offset > mapping->size_bytes || length > mapping->size_bytes - offset) {
        return core::Result<std::vector<std::uint8_t>>::Failure(
            Denied("Backup read exceeds verified partition capacity."));
    }

    std::vector<std::uint8_t> result;
    result.reserve(length);
    std::uint64_t current_offset = offset;
    std::uint32_t remaining = length;
    while (remaining > 0) {
        const auto amount = std::min(remaining, kRegionReadBytes);
        auto region = reader_.Read(mapping->opaque_target_reference,
                                   current_offset, amount);
        if (!region.ok()) {
            return core::Result<std::vector<std::uint8_t>>::Failure(region.error());
        }
        if (region.value().size() != amount) {
            return core::Result<std::vector<std::uint8_t>>::Failure(
                {core::ErrorCode::kIoFailure,
                 "Read-only partition adapter returned a short region.",
                 "verified-catalog-backup-source", false, false});
        }
        result.insert(result.end(), region.value().begin(), region.value().end());
        current_offset += amount;
        remaining -= amount;
    }
    return core::Result<std::vector<std::uint8_t>>::Success(std::move(result));
} catch (...) {
    return core::Result<std::vector<std::uint8_t>>::Failure(
        {core::ErrorCode::kInternalError,
         "Partition catalog, mapping, or read-only region provider threw during backup read.",
         "verified-catalog-backup-source", false, false});
}

core::Result<std::uint32_t>
VerifiedCatalogBackupPartitionSource::OnDestinationMounted(
    const std::string& destination_reference) {
    if (destination_reference.empty() || destination_reference.size() > 512 ||
        !ResumeReads()) {
        return core::Result<std::uint32_t>::Failure(Denied(
            "Partition read gate could not be opened for the mounted destination."));
    }
    return core::Result<std::uint32_t>::Success(1);
}

core::Result<bool>
VerifiedCatalogBackupPartitionSource::OnDestinationUnmounting(
    const std::string& destination_reference) {
    if (destination_reference.empty() || destination_reference.size() > 512) {
        return core::Result<bool>::Failure(Invalid(
            "Partition lifecycle destination reference is invalid."));
    }
    if (!CloseAndDrainReads(std::chrono::seconds(5))) {
        return core::Result<bool>::Failure(Denied(
            "Active partition reads did not drain; partition resources must remain pinned."));
    }
    return core::Result<bool>::Success(true);
}

}  // namespace adamz::device
