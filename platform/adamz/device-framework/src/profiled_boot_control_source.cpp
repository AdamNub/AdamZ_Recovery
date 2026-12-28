#include "adamz/device/profiled_boot_control_source.h"

#include <algorithm>
#include <utility>

#include "adamz/device/signed_profile_payload_decoder.h"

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
    const VerifiedDeviceProfilePayload& authenticated_profile,
    std::string expected_profile_reference,
    IReadOnlyPartitionRegionReader& reader)
    : authenticated_profile_(authenticated_profile),
      expected_profile_reference_(std::move(expected_profile_reference)),
      reader_(reader) {}

core::Result<BootControlMetadataEvidence>
ProfiledBootControlMetadataSource::ReadBootControlMetadata(
    const PartitionCatalogSnapshot& catalog,
    const std::vector<VerifiedPartitionMapping>& mappings) {
    if (!catalog.identity.verified || catalog.identity.hardware_id.empty() ||
        catalog.generation == 0 || expected_profile_reference_.empty() ||
        expected_profile_reference_.size() > 256) {
        return core::Result<BootControlMetadataEvidence>::Failure(
            Denied("Verified catalog and exact profile identity are required."));
    }

    const auto regions =
        SignedDeviceProfilePayloadDecoder().DecodeBootControlRegions(authenticated_profile_);
    if (!regions.ok()) {
        return core::Result<BootControlMetadataEvidence>::Failure(regions.error());
    }

    const BootControlRegionProfile* selected = nullptr;
    for (const auto& region : regions.value()) {
        if (region.hardware_id == catalog.identity.hardware_id &&
            region.profile_reference == expected_profile_reference_) {
            if (selected != nullptr) {
                return core::Result<BootControlMetadataEvidence>::Failure(
                    Denied("Authenticated profile contains ambiguous boot-control regions."));
            }
            selected = &region;
        }
    }
    if (selected == nullptr) {
        return core::Result<BootControlMetadataEvidence>::Failure(
            Denied("No authenticated boot-control region matches this hardware and profile."));
    }
    const auto& profile = *selected;
    if (profile.byte_length != kBootloaderControlV1Size) {
        return core::Result<BootControlMetadataEvidence>::Failure(
            Invalid("AOSP bootloader_control v1 profile region must be exactly 32 bytes."));
    }

    const auto partition = std::find_if(
        catalog.partitions.begin(), catalog.partitions.end(),
        [&](const recovery::PartitionInfo& item) {
            return item.logical_name == profile.source_partition;
        });
    if (partition == catalog.partitions.end() ||
        profile.byte_offset > partition->size_bytes ||
        profile.byte_length > partition->size_bytes - profile.byte_offset) {
        return core::Result<BootControlMetadataEvidence>::Failure(
            Denied("Profile-defined boot-control region exceeds the catalogued partition."));
    }

    const auto mapping = std::find_if(
        mappings.begin(), mappings.end(),
        [&](const VerifiedPartitionMapping& item) {
            return item.logical_name == profile.source_partition;
        });
    if (mapping == mappings.end() ||
        mapping->catalog_generation != catalog.generation ||
        mapping->size_bytes != partition->size_bytes ||
        mapping->opaque_target_reference.empty() ||
        mapping->verification_evidence_reference.empty()) {
        return core::Result<BootControlMetadataEvidence>::Failure(
            Denied("A current verified opaque mapping for the source partition is required."));
    }

    auto read = reader_.Read(mapping->opaque_target_reference,
                             profile.byte_offset, profile.byte_length);
    if (!read.ok()) {
        return core::Result<BootControlMetadataEvidence>::Failure(read.error());
    }
    if (read.value().size() != profile.byte_length) {
        return core::Result<BootControlMetadataEvidence>::Failure(
            {core::ErrorCode::kIoFailure,
             "Read-only metadata reader returned a short or oversized region.",
             "profiled-boot-control-source", false, false});
    }

    return core::Result<BootControlMetadataEvidence>::Success({
        catalog.identity.hardware_id,
        catalog.generation,
        profile.source_partition,
        profile.byte_offset,
        std::move(read.value()),
        profile.evidence_reference + ":" + mapping->verification_evidence_reference});
}

}  // namespace adamz::device
