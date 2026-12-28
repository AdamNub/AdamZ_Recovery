#include "adamz/device/boot_control_metadata.h"

#include <algorithm>
#include <limits>

namespace adamz::device {
namespace {

constexpr std::uint32_t kBootloaderControlMagic = 0x42414342;
constexpr std::uint8_t kBootloaderControlVersion = 1;
constexpr std::uint8_t kMaximumSlotPriority = 15;
constexpr std::uint8_t kMaximumTriesRemaining = 7;

core::Error Invalid(const std::string& message) {
    return {core::ErrorCode::kInvalidArgument, message,
            "boot-control-metadata", false, false};
}

core::Error Denied(const std::string& message) {
    return {core::ErrorCode::kPreconditionFailed, message,
            "boot-control-metadata", false, false};
}

std::uint32_t ReadLe32(const std::vector<std::uint8_t>& bytes,
                       std::size_t offset) {
    return static_cast<std::uint32_t>(bytes[offset]) |
        (static_cast<std::uint32_t>(bytes[offset + 1]) << 8) |
        (static_cast<std::uint32_t>(bytes[offset + 2]) << 16) |
        (static_cast<std::uint32_t>(bytes[offset + 3]) << 24);
}

std::uint32_t Crc32(const std::vector<std::uint8_t>& bytes,
                    std::size_t length) {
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
        [&](const recovery::PartitionInfo& partition) {
            return partition.logical_name == name;
        });
    return it == catalog.partitions.end() ? nullptr : &*it;
}

}  // namespace

core::Result<ParsedBootControlMetadata> ParseBootloaderControlV1(
    const std::vector<std::uint8_t>& bytes) {
    if (bytes.size() != kBootloaderControlV1Size) {
        return core::Result<ParsedBootControlMetadata>::Failure(
            Invalid("Bootloader control record must be exactly 56 bytes."));
    }
    if (bytes[0] != '_' || (bytes[1] != 'a' && bytes[1] != 'b') ||
        bytes[2] != 0 || bytes[3] != 0) {
        return core::Result<ParsedBootControlMetadata>::Failure(
            Invalid("Bootloader control active-slot suffix is malformed."));
    }
    if (ReadLe32(bytes, 4) != kBootloaderControlMagic ||
        bytes[8] != kBootloaderControlVersion) {
        return core::Result<ParsedBootControlMetadata>::Failure(
            Invalid("Bootloader control magic or version is unsupported."));
    }

    const std::uint8_t slot_count = bytes[9];
    const std::uint8_t recovery_tries = bytes[10];
    if (slot_count < 2 || slot_count > 4 ||
        recovery_tries > kMaximumTriesRemaining || bytes[11] != 0) {
        return core::Result<ParsedBootControlMetadata>::Failure(
            Invalid("Bootloader control slot count or reserved fields are invalid."));
    }
    const std::size_t active_index = bytes[1] == 'a' ? 0 : 1;
    if (active_index >= slot_count) {
        return core::Result<ParsedBootControlMetadata>::Failure(
            Invalid("Active slot is outside the declared slot count."));
    }

    ParsedBootControlMetadata parsed;
    parsed.active_slot.assign(1, static_cast<char>(bytes[1]));
    parsed.version = bytes[8];
    parsed.slot_count = slot_count;
    parsed.recovery_tries_remaining = recovery_tries;
    parsed.stored_crc32 = ReadLe32(bytes, 52);

    for (std::size_t i = 0; i < 4; ++i) {
        const std::size_t offset = 12 + i * 8;
        const std::uint8_t priority = bytes[offset];
        const std::uint8_t tries = bytes[offset + 1];
        const std::uint8_t successful = bytes[offset + 2];
        const std::uint8_t verity = bytes[offset + 3];
        if (priority > kMaximumSlotPriority || tries > kMaximumTriesRemaining ||
            successful > 1 || verity > 1) {
            return core::Result<ParsedBootControlMetadata>::Failure(
                Invalid("Slot metadata contains an out-of-range field."));
        }
        for (std::size_t reserved = 4; reserved < 8; ++reserved) {
            if (bytes[offset + reserved] != 0) {
                return core::Result<ParsedBootControlMetadata>::Failure(
                    Invalid("Slot metadata reserved bytes must be zero."));
            }
        }
        parsed.slots.push_back({priority, tries, successful == 1, verity == 1});
    }

    for (std::size_t i = 44; i < 52; ++i) {
        if (bytes[i] != 0) {
            return core::Result<ParsedBootControlMetadata>::Failure(
                Invalid("Bootloader control reserved bytes must be zero."));
        }
    }
    if (Crc32(bytes, 52) != parsed.stored_crc32) {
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
    IBootControlMetadataSource& source) const {
    if (!catalog.identity.verified || catalog.identity.hardware_id.empty() ||
        catalog.generation == 0 || topology.catalog_generation != catalog.generation ||
        topology.scheme == SlotScheme::kNonA ||
        topology.verification_evidence_reference.empty()) {
        return core::Result<VerifiedBootControlMetadata>::Failure(
            Denied("A current verified A/B topology and partition catalog are required."));
    }

    auto evidence_result = source.ReadBootControlMetadata();
    if (!evidence_result.ok()) {
        return core::Result<VerifiedBootControlMetadata>::Failure(
            evidence_result.error());
    }
    const auto& evidence = evidence_result.value();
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
    if (parsed.value().active_slot != topology.active_slot) {
        return core::Result<VerifiedBootControlMetadata>::Failure(
            Denied("Bootloader active slot conflicts with verified slot topology."));
    }
    if (parsed.value().slot_count != 2 &&
        topology.slotted_partition_bases.empty()) {
        return core::Result<VerifiedBootControlMetadata>::Failure(
            Denied("A/B boot-control metadata has no corresponding slotted partition inventory."));
    }

    return core::Result<VerifiedBootControlMetadata>::Success({
        parsed.value(), evidence.hardware_id, evidence.catalog_generation,
        evidence.source_partition, evidence.byte_offset, evidence.evidence_reference});
}

}  // namespace adamz::device
