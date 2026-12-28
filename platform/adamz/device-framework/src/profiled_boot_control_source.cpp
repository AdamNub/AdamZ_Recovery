#include "adamz/device/profiled_boot_control_source.h"

#include <algorithm>
#include <utility>

namespace adamz::device {
namespace {
core::Error Denied(const std::string& message) {
    return {core::ErrorCode::kPreconditionFailed, message,
            "profiled-boot-control-source", false, false};
}
core::Error Invalid(const std::string& message) {
    return {core::ErrorCode::kInvalidArgument, message,
            "profiled-boot-control-source", false, false};
}
}  // namespace

ProfiledBootControlMetadataSource::ProfiledBootControlMetadataSource(
    PartitionCatalogSnapshot catalog,
    std::vector<VerifiedPartitionMapping> mappings,
    BootControlRegionProfile profile,
    IReadOnlyPartitionRegionReader& reader)
    : catalog_(std::move(catalog)), mappings_(std::move(mappings)),
      profile_(std::move(profile)), reader_(reader) {}

core::Result<BootControlMetadataEvidence>
ProfiledBootControlMetadataSource::ReadBootControlMetadata() {
    if (!catalog_.identity.verified || catalog_.identity.hardware_id.empty() ||
        catalog_.generation == 0 || profile_.hardware_id.empty() ||
        profile_.profile_reference.empty() || profile_.profile_reference.size() > 256 ||
        profile_.evidence_reference.empty() || profile_.evidence_reference.size() > 256 ||
        profile_.source_partition.empty() || profile_.source_partition.size() > 128) {
        return core::Result<BootControlMetadataEvidence>::Failure(
            Denied("Verified catalog and complete profile region evidence are required."));
    }
    if (profile_.hardware_id != catalog_.identity.hardware_id) {
        return core::Result<BootControlMetadataEvidence>::Failure(
            Denied("Boot-control profile belongs to a different hardware identity."));
    }
    if (profile_.byte_length != kBootloaderControlV1Size) {
        return core::Result<BootControlMetadataEvidence>::Failure(
            Invalid("AOSP bootloader_control v1 profile region must be exactly 32 bytes."));
    }

    const auto partition = std::find_if(
        catalog_.partitions.begin(), catalog_.partitions.end(),
        [&](const recovery::PartitionInfo& item) {
            return item.logical_name == profile_.source_partition;
        });
    if (partition == catalog_.partitions.end() ||
        profile_.byte_offset > partition->size_bytes ||
        profile_.byte_length > partition->size_bytes - profile_.byte_offset) {
        return core::Result<BootControlMetadataEvidence>::Failure(
            Denied("Profile-defined boot-control region exceeds the catalogued partition."));
    }

    const auto mapping = std::find_if(
        mappings_.begin(), mappings_.end(),
        [&](const VerifiedPartitionMapping& item) {
            return item.logical_name == profile_.source_partition;
        });
    if (mapping == mappings_.end() ||
        mapping->catalog_generation != catalog_.generation ||
        mapping->size_bytes != partition->size_bytes ||
        mapping->opaque_target_reference.empty() ||
        mapping->verification_evidence_reference.empty()) {
        return core::Result<BootControlMetadataEvidence>::Failure(
            Denied("A current verified opaque mapping for the source partition is required."));
    }

    auto read = reader_.Read(mapping->opaque_target_reference,
                             profile_.byte_offset, profile_.byte_length);
    if (!read.ok()) {
        return core::Result<BootControlMetadataEvidence>::Failure(read.error());
    }
    if (read.value().size() != profile_.byte_length) {
        return core::Result<BootControlMetadataEvidence>::Failure(
            {core::ErrorCode::kIoFailure,
             "Read-only metadata reader returned a short or oversized region.",
             "profiled-boot-control-source", false, false});
    }

    return core::Result<BootControlMetadataEvidence>::Success({
        catalog_.identity.hardware_id,
        catalog_.generation,
        profile_.source_partition,
        profile_.byte_offset,
        std::move(read.value()),
        profile_.evidence_reference + ":" + mapping->verification_evidence_reference});
}

}  // namespace adamz::device
