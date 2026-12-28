#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "adamz/device/boot_control_metadata.h"
#include "adamz/device/partition_mapping.h"

namespace adamz::device {

class VerifiedDeviceProfilePayload;

// Read-only location data decoded exclusively from an authenticated AZPF v2
// payload. The source itself accepts the opaque verified payload, not a
// caller-constructed region descriptor.
class IReadOnlyPartitionRegionReader {
public:
    virtual ~IReadOnlyPartitionRegionReader() = default;
    virtual core::Result<std::vector<std::uint8_t>> Read(
        const std::string& opaque_target_reference,
        std::uint64_t byte_offset,
        std::uint32_t byte_length) = 0;
};

// Resolves a signed-profile-defined metadata region through a catalog-bound
// opaque partition mapping. No filesystem path is accepted or opened here.
class ProfiledBootControlMetadataSource final : public IBootControlMetadataSource {
public:
    ProfiledBootControlMetadataSource(
        PartitionCatalogSnapshot catalog,
        std::vector<VerifiedPartitionMapping> mappings,
        const VerifiedDeviceProfilePayload& authenticated_profile,
        std::string expected_profile_reference,
        IReadOnlyPartitionRegionReader& reader);

    core::Result<BootControlMetadataEvidence> ReadBootControlMetadata() override;

private:
    PartitionCatalogSnapshot catalog_;
    std::vector<VerifiedPartitionMapping> mappings_;
    const VerifiedDeviceProfilePayload& authenticated_profile_;
    std::string expected_profile_reference_;
    IReadOnlyPartitionRegionReader& reader_;
};

}  // namespace adamz::device
