#pragma once

#include "adamz/backup/backup_destination_lifecycle_participant.h"
#include "adamz/backup/partition_read_operation_gate.h"
#include "adamz/backup/streaming_backup_service.h"

#include <chrono>
#include "adamz/device/current_catalog_block_device_resolver.h"
#include "adamz/device/profiled_boot_control_source.h"

namespace adamz::device {

// Bridges fresh partition-catalog and mapping evidence to the backup engine.
// Each read re-verifies the mapping and delegates block-node checks to the
// supplied read-only region reader; this adapter never exposes raw paths.
class VerifiedCatalogBackupPartitionSource final
    : public backup::IBackupPartitionSource,
      public backup::IBackupDestinationLifecycleParticipant {
public:
    VerifiedCatalogBackupPartitionSource(
        PartitionCatalog& catalog,
        IPartitionMappingEvidenceSource& mappings,
        IReadOnlyPartitionRegionReader& reader,
        backup::PartitionReadOperationGate& operation_gate)
        : catalog_(catalog), mappings_(mappings), reader_(reader),
          operation_gate_(operation_gate) {}

    // Device lifecycle adapters must call CloseAndDrainReads before releasing
    // partition resources; a timeout keeps admission closed for a safe retry.
    bool CloseAndDrainReads(std::chrono::milliseconds timeout) {
        return operation_gate_.CloseAndDrain(timeout);
    }
    bool ResumeReads() { return operation_gate_.Open(); }
    core::Result<std::uint32_t> OnDestinationMounted(
        const std::string& destination_reference) override;
    core::Result<bool> OnDestinationUnmounting(
        const std::string& destination_reference) override;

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
    backup::PartitionReadOperationGate& operation_gate_;
    PartitionMappingVerifier verifier_;
};

}  // namespace adamz::device
