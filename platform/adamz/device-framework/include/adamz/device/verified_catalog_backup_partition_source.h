#pragma once

#include "adamz/backup/streaming_backup_service.h"
#include "adamz/device/current_catalog_block_device_resolver.h"
#include "adamz/device/profiled_boot_control_source.h"

namespace adamz::device {

// Bridges fresh partition-catalog and mapping evidence to the backup engine.
// Each read re-verifies the mapping and delegates block-node checks to the
// supplied read-only region reader; this adapter never exposes raw paths.
class VerifiedCatalogBackupPartitionSource final
    : public backup::IBackupPartitionSource {
public:
    VerifiedCatalogBackupPartitionSource(
        PartitionCatalog& catalog,
        IPartitionMappingEvidenceSource& mappings,
        IReadOnlyPartitionRegionReader& reader)
        : catalog_(catalog), mappings_(mappings), reader_(reader) {}

    core::Result<backup::BackupDeviceSnapshot> Snapshot() override;
    core::Result<std::vector<std::uint8_t>> Read(
        const std::string& logical_partition,
        std::uint64_t catalog_generation,
        std::uint64_t offset,
        std::uint32_t length) override;

private:
    core::Result<std::vector<VerifiedPartitionMapping>> CurrentMappings(
        const PartitionCatalogSnapshot& snapshot);

    PartitionCatalog& catalog_;
    IPartitionMappingEvidenceSource& mappings_;
    IReadOnlyPartitionRegionReader& reader_;
    PartitionMappingVerifier verifier_;
};

}  // namespace adamz::device
