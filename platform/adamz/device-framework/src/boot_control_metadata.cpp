#include "adamz/device/boot_control_metadata.h"

#include <algorithm>
#include <utility>

namespace adamz::device {
namespace {
constexpr std::uint32_t kBootloaderControlMagic = 0x42414342;
constexpr std::uint8_t kBootloaderControlVersion = 1;

core::Error Invalid(const std::string& message) {
    return {core::ErrorCode::kInvalidArgument, message, "boot-control-metadata", false, false};
}
core::Error Denied(const std::string& message) {
    return {core::ErrorCode::kPreconditionFailed, message, "boot-control-metadata", false, false};
}
std::uint32_t ReadLe32(const std::vector<std::uint8_t>& bytes, std::size_t offset) {
    return static_cast<std::uint32_t>(bytes[offset]) |
        (static_cast<std::uint32_t>(bytes[offset + 1]) << 8) |
        (static_cast<std::uint32_t>(bytes[offset + 2]) << 16) |
        (static_cast<std::uint32_t>(bytes[offset + 3]) << 24);
}
std::uint32_t Crc32(const std::vector<std::uint8_t>& bytes, std::size_t length) {
    std::uint32_t crc = 0xffffffffU;
    for (std::size_t i = 0; i < length; ++i) {
        crc ^= bytes[i];
        for (unsigned bit = 0; bit < 8; ++bit) {
            const std::uint32_t mask = 0U - (crc & 1U);
            crc = (crc >> 1) ^ (0xedb88320U & mask);
        }
    }
    return crc ^ 0xffffffffU;
}
const recovery::PartitionInfo* FindPartition(
    const PartitionCatalogSnapshot& catalog, const std::string& name) {
    const auto it = std::find_if(catalog.partitions.begin(), catalog.partitions.end(),
        [&](const recovery::PartitionInfo& p) { return p.logical_name == name; });
    return it == catalog.partitions.end() ? nullptr : &*it;
}
}  // namespace

core::Result<ParsedBootControlMetadata> ParseBootloaderControlV1(
    const std::vector<std::uint8_t>& bytes) {
    if (bytes.size() != kBootloaderControlV1Size) {
        return core::Result<ParsedBootControlMetadata>::Failure(
            Invalid("AOSP bootloader_control v1 must be exactly 32 bytes."));
    }
    if (bytes[0] != '_' || (bytes[1] < 'a' || bytes[1] > 'd') ||
        bytes[2] != 0 || bytes[3] != 0) {
        return core::Result<ParsedBootControlMetadata>::Failure(
            Invalid("Bootloader control active-slot suffix is malformed."));
    }
    if (ReadLe32(bytes, 4) != kBootloaderControlMagic ||
        bytes[8] != kBootloaderControlVersion) {
        return core::Result<ParsedBootControlMetadata>::Failure(
            Invalid("Bootloader control magic or version is unsupported."));
    }

    const std::uint8_t slot_count = bytes[9] & 0x07;
    const std::uint8_t recovery_tries = (bytes[9] >> 3) & 0x07;
    if (slot_count < 2 || slot_count > 4 || (bytes[9] & 0xc0) != 0 || bytes[10] != 0 || bytes[11] != 0) {
        return core::Result<ParsedBootControlMetadata>::Failure(
            Invalid("Bootloader control slot count or reserved fields are invalid."));
    }
    const std::size_t active_index = static_cast<std::size_t>(bytes[1] - 'a');
    if (active_index >= slot_count) {
        return core::Result<ParsedBootControlMetadata>::Failure(
            Invalid("Active slot is outside the declared slot count."));
    }

    ParsedBootControlMetadata parsed;
    parsed.active_slot.assign(1, static_cast<char>(bytes[1]));
    parsed.version = bytes[8];
    parsed.slot_count = slot_count;
    parsed.recovery_tries_remaining = recovery_tries;
    parsed.stored_crc32 = ReadLe32(bytes, 28);

    for (std::size_t i = 0; i < 4; ++i) {
        const std::size_t offset = 12 + i * 2;
        const std::uint8_t priority_and_tries = bytes[offset];
        const std::uint8_t verity_and_reserved = bytes[offset + 1];
        const std::uint8_t priority = priority_and_tries & 0x0f;
        const std::uint8_t tries = (priority_and_tries >> 4) & 0x07;
        const bool successful = (priority_and_tries & 0x80) != 0;
        const bool verity = (verity_and_reserved & 0x01) != 0;
        if ((verity_and_reserved & 0xfe) != 0) {
            return core::Result<ParsedBootControlMetadata>::Failure(
                Invalid("Slot metadata reserved bits must be zero."));
        }
        parsed.slots.push_back({priority, tries, successful, verity});
    }
    for (std::size_t i = 20; i < 28; ++i) {
        if (bytes[i] != 0) {
            return core::Result<ParsedBootControlMetadata>::Failure(
                Invalid("Bootloader control reserved bytes must be zero."));
        }
    }
    if (Crc32(bytes, 28) != parsed.stored_crc32) {
        return core::Result<ParsedBootControlMetadata>::Failure(
            {core::ErrorCode::kIntegrityFailure,
             "Bootloader control CRC32 verification failed.",
             "boot-control-metadata", false, false});
    }

    const auto& active = parsed.slots[active_index];
    if (active.priority == 0 || active.verity_corrupted ||
        (!active.successful_boot && active.tries_remaining == 0)) {
        return core::Result<ParsedBootControlMetadata>::Failure(
            Denied("Bootloader control marks the selected active slot unbootable."));
    }
    return core::Result<ParsedBootControlMetadata>::Success(std::move(parsed));
}

core::Result<VerifiedBootControlMetadata> BootControlMetadataDiscovery::Discover(
    const PartitionCatalogSnapshot& catalog,
    const VerifiedSlotTopology& topology,
    const std::vector<VerifiedPartitionMapping>& mappings,
    IBootControlMetadataSource& source) const {
    if (!catalog.identity.verified || catalog.identity.hardware_id.empty() ||
        catalog.generation == 0 || topology.catalog_generation != catalog.generation ||
        topology.scheme == SlotScheme::kNonA ||
        topology.verification_evidence_reference.empty()) {
        return core::Result<VerifiedBootControlMetadata>::Failure(
            Denied("A current verified A/B topology and partition catalog are required."));
    }

    SlotTopologyEvidence topology_evidence;
    topology_evidence.hardware_id = catalog.identity.hardware_id;
    topology_evidence.catalog_generation = catalog.generation;
    topology_evidence.scheme = topology.scheme;
    topology_evidence.active_slot = topology.active_slot;
    topology_evidence.virtual_ab_metadata_present = topology.virtual_ab_metadata_present;
    topology_evidence.slotted_partition_bases = topology.slotted_partition_bases;
    topology_evidence.groups = topology.groups;
    topology_evidence.probe_evidence_reference = topology.verification_evidence_reference;
    topology_evidence.available_slots = topology.available_slots;
    auto checked_topology = SlotTopologyVerifier{}.Verify(catalog, topology_evidence);
    if (!checked_topology.ok()) {
        return core::Result<VerifiedBootControlMetadata>::Failure(checked_topology.error());
    }

    auto result = source.ReadBootControlMetadata(catalog, mappings);
    if (!result.ok()) {
        return core::Result<VerifiedBootControlMetadata>::Failure(result.error());
    }
    const auto& evidence = result.value();
    if (evidence.hardware_id != catalog.identity.hardware_id ||
        evidence.catalog_generation != catalog.generation ||
        evidence.evidence_reference.empty() || evidence.evidence_reference.size() > 256 ||
        evidence.source_partition.empty() || evidence.source_partition.size() > 128) {
        return core::Result<VerifiedBootControlMetadata>::Failure(
            Denied("Boot-control evidence is stale, incomplete, or from another device."));
    }
    const auto* partition = FindPartition(catalog, evidence.source_partition);
    if (partition == nullptr || evidence.byte_offset > partition->size_bytes ||
        kBootloaderControlV1Size > partition->size_bytes - evidence.byte_offset) {
        return core::Result<VerifiedBootControlMetadata>::Failure(
            Denied("Boot-control metadata region is outside the catalogued source partition."));
    }

    auto parsed = ParseBootloaderControlV1(evidence.bytes);
    if (!parsed.ok()) {
        return core::Result<VerifiedBootControlMetadata>::Failure(parsed.error());
    }
    if (parsed.value().slot_count != checked_topology.value().available_slots.size()) {
        return core::Result<VerifiedBootControlMetadata>::Failure(
            Denied("Boot-control slot count conflicts with the verified slot topology."));
    }
    if (parsed.value().active_slot != checked_topology.value().active_slot) {
        return core::Result<VerifiedBootControlMetadata>::Failure(
            Denied("Bootloader active slot conflicts with verified slot topology."));
    }
    return core::Result<VerifiedBootControlMetadata>::Success({
        parsed.value(), evidence.hardware_id, evidence.catalog_generation,
        evidence.source_partition, evidence.byte_offset, evidence.evidence_reference});
}

}  // namespace adamz::device
