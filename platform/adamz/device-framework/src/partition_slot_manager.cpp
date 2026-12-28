#include "adamz/device/partition_slot_manager.h"

#include <algorithm>
#include <utility>

namespace adamz::device {
namespace {

core::Error Invalid(const std::string& message) {
    return {core::ErrorCode::kInvalidArgument, message,
            "partition-slot-manager", false, false};
}

core::Error Denied(const std::string& message) {
    return {core::ErrorCode::kPreconditionFailed, message,
            "partition-slot-manager", false, false};
}

const VerifiedPartitionMapping* FindMapping(
    const VerifiedDeviceDiscovery& discovery, const std::string& logical_name) {
    const auto it = std::find_if(
        discovery.mappings.begin(), discovery.mappings.end(),
        [&](const VerifiedPartitionMapping& mapping) {
            return mapping.logical_name == logical_name;
        });
    return it == discovery.mappings.end() ? nullptr : &*it;
}

}  // namespace

core::Result<PartitionManagementSnapshot> PartitionSlotManager::Inspect() {
    auto discovered = discovery_.Discover();
    if (!discovered.ok()) {
        return core::Result<PartitionManagementSnapshot>::Failure(discovered.error());
    }

    const auto& snapshot = discovered.value().catalog;
    PartitionManagementSnapshot report;
    report.hardware_id = snapshot.identity.hardware_id;
    report.catalog_generation = snapshot.generation;
    report.slot_scheme = discovered.value().topology.scheme;
    report.active_slot = discovered.value().topology.active_slot;
    report.available_slots = discovered.value().topology.available_slots;
    report.slotted_partition_bases =
        discovered.value().topology.slotted_partition_bases;
    report.partitions.reserve(snapshot.partitions.size());

    for (const auto& partition : snapshot.partitions) {
        const auto* mapping = FindMapping(discovered.value(), partition.logical_name);
        const bool verified = mapping != nullptr &&
            mapping->catalog_generation == snapshot.generation &&
            mapping->size_bytes == partition.size_bytes &&
            !mapping->opaque_target_reference.empty() &&
            !mapping->verification_evidence_reference.empty();
        report.partitions.push_back({
            partition.logical_name, partition.size_bytes, partition.filesystem,
            partition.mountable, partition.writable, verified});
    }

    return core::Result<PartitionManagementSnapshot>::Success(std::move(report));
}

core::Result<ResolvedPartitionTarget> PartitionSlotManager::ResolveTarget(
    const std::string& partition_or_base,
    const std::optional<std::string>& slot) {
    if (partition_or_base.empty() || partition_or_base.size() > 128) {
        return core::Result<ResolvedPartitionTarget>::Failure(
            Invalid("Partition name must contain between 1 and 128 characters."));
    }

    auto discovered = discovery_.Discover();
    if (!discovered.ok()) {
        return core::Result<ResolvedPartitionTarget>::Failure(discovered.error());
    }

    const auto& snapshot = discovered.value().catalog;
    const auto& topology = discovered.value().topology;
    const bool is_slotted_base = std::find(
        topology.slotted_partition_bases.begin(),
        topology.slotted_partition_bases.end(), partition_or_base) !=
        topology.slotted_partition_bases.end();

    std::string logical_name = partition_or_base;
    std::optional<std::string> resolved_slot;
    if (is_slotted_base) {
        if (!slot.has_value()) {
            return core::Result<ResolvedPartitionTarget>::Failure(
                Invalid("A slot suffix is required for this slotted partition."));
        }
        if (std::find(topology.available_slots.begin(), topology.available_slots.end(),
                      *slot) == topology.available_slots.end()) {
            return core::Result<ResolvedPartitionTarget>::Failure(
                Denied("Requested slot is not present in the verified topology."));
        }
        logical_name += "_" + *slot;
        resolved_slot = slot;
    } else if (slot.has_value()) {
        return core::Result<ResolvedPartitionTarget>::Failure(
            Invalid("A slot cannot be applied to a non-slotted partition name."));
    }

    const auto partition = std::find_if(
        snapshot.partitions.begin(), snapshot.partitions.end(),
        [&](const recovery::PartitionInfo& item) {
            return item.logical_name == logical_name;
        });
    if (partition == snapshot.partitions.end()) {
        return core::Result<ResolvedPartitionTarget>::Failure(
            Denied("Requested partition is absent from the fresh verified catalog."));
    }

    const auto* mapping = FindMapping(discovered.value(), logical_name);
    if (mapping == nullptr ||
        mapping->catalog_generation != snapshot.generation ||
        mapping->size_bytes != partition->size_bytes ||
        mapping->opaque_target_reference.empty() ||
        mapping->verification_evidence_reference.empty()) {
        return core::Result<ResolvedPartitionTarget>::Failure(
            Denied("Partition has no complete generation-matched verified mapping."));
    }

    return core::Result<ResolvedPartitionTarget>::Success({
        snapshot.identity.hardware_id,
        logical_name,
        std::move(resolved_slot),
        partition->size_bytes,
        snapshot.generation,
        mapping->opaque_target_reference,
        mapping->verification_evidence_reference});
}

}  // namespace adamz::device
