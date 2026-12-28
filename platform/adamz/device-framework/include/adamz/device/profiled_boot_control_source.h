#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "adamz/device/boot_control_metadata.h"

namespace adamz::device {

class VerifiedDeviceProfilePayload;

class IReadOnlyPartitionRegionReader {
public:
    virtual ~IReadOnlyPartitionRegionReader() = default;
    virtual core::Result<std::vector<std::uint8_t>> Read(
        const std::string& opaque_target_reference,
        std::uint64_t byte_offset,
        std::uint32_t byte_length) = 0;
};

// Uses the current discovery generation supplied at read time. This avoids
// retaining stale catalog/mapping snapshots across device rediscovery.
class ProfiledBootControlMetadataSource final : public IBootControlMetadataSource {
public:
    ProfiledBootControlMetadataSource(
        const VerifiedDeviceProfilePayload& authenticated_profile,
        std::string expected_profile_reference,
        IReadOnlyPartitionRegionReader& reader);

    core::Result<BootControlMetadataEvidence> ReadBootControlMetadata(
        const PartitionCatalogSnapshot& catalog,
        const std::vector<VerifiedPartitionMapping>& mappings) override;

private:
    const VerifiedDeviceProfilePayload& authenticated_profile_;
    std::string expected_profile_reference_;
    IReadOnlyPartitionRegionReader& reader_;
};

}  // namespace adamz::device
