#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "adamz/device/boot_control_metadata.h"
#include "adamz/device/partition_mapping.h"

namespace adamz::device {

// Read-only location data that must come from a reviewed, authenticated
// device profile. This structure is configuration, never authorization.
struct BootControlRegionProfile {
    std::string hardware_id;
    std::string profile_reference;
    std::string source_partition;
    std::uint64_t byte_offset{0};
    std::uint32_t byte_length{0};
    std::string evidence_reference;
};

class IReadOnlyPartitionRegionReader {
public:
    virtual ~IReadOnlyPartitionRegionReader() = default;
    virtual core::Result<std::vector<std::uint8_t>> Read(
        const std::string& opaque_target_reference,
        std::uint64_t byte_offset,
        std::uint32_t byte_length) = 0;
};

// Resolves a profile-defined metadata region through a catalog-bound opaque
// partition mapping. The reader implementation owns safe FD/device resolution;
// this adapter never accepts or opens a filesystem path.
class ProfiledBootControlMetadataSource final : public IBootControlMetadataSource {
public:
    ProfiledBootControlMetadataSource(
        PartitionCatalogSnapshot catalog,
        std::vector<VerifiedPartitionMapping> mappings,
        BootControlRegionProfile profile,
        IReadOnlyPartitionRegionReader& reader);

    core::Result<BootControlMetadataEvidence> ReadBootControlMetadata() override;

private:
    PartitionCatalogSnapshot catalog_;
    std::vector<VerifiedPartitionMapping> mappings_;
    BootControlRegionProfile profile_;
    IReadOnlyPartitionRegionReader& reader_;
};

}  // namespace adamz::device
