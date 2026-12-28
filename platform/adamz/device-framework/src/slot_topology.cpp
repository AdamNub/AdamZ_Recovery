#include "adamz/device/slot_topology.h"

#include <algorithm>
#include <cctype>
#include <set>
#include <utility>

namespace adamz::device {
namespace {
core::Error Invalid(const std::string& message) {
    return core::Error{core::ErrorCode::kInvalidArgument, message, "", false, false};
}
core::Error Denied(const std::string& message) {
    return core::Error{core::ErrorCode::kPreconditionFailed, message, "", false, false};
}
bool ValidName(const std::string& value) {
    if (value.empty() || value.size() > 128 || value == "." || value == "..") return false;
    for (unsigned char c : value) {
        if (!(std::isalnum(c) || c == '_' || c == '-' || c == '.')) return false;
    }
    return true;
}
bool HasPartition(const PartitionCatalogSnapshot& catalog, const std::string& name) {
    return std::any_of(catalog.partitions.begin(), catalog.partitions.end(),
        [&](const recovery::PartitionInfo& p) { return p.logical_name == name; });
}
}  // namespace

core::Result<VerifiedSlotTopology> SlotTopologyVerifier::Verify(
    const PartitionCatalogSnapshot& catalog,
    const SlotTopologyEvidence& evidence) const {
    if (!catalog.identity.verified || catalog.identity.hardware_id.empty() ||
        catalog.generation == 0 || catalog.partitions.empty()) {
        return core::Result<VerifiedSlotTopology>::Failure(
            Denied("A verified current partition catalog is required."));
    }
    if (evidence.hardware_id != catalog.identity.hardware_id ||
        evidence.catalog_generation != catalog.generation) {
        return core::Result<VerifiedSlotTopology>::Failure(
            Denied("Slot topology evidence belongs to another device or stale catalog."));
    }
    if (evidence.probe_evidence_reference.empty() ||
        evidence.probe_evidence_reference.size() > 256) {
        return core::Result<VerifiedSlotTopology>::Failure(
            Invalid("Slot topology probe evidence reference is required."));
    }

    if (evidence.scheme != SlotScheme::kNonA && evidence.scheme != SlotScheme::kAb && evidence.scheme != SlotScheme::kVirtualAb && evidence.scheme != SlotScheme::kMultiSlot) {
        return core::Result<VerifiedSlotTopology>::Failure(Invalid("Slot scheme value is unsupported."));
    }

    if (evidence.scheme == SlotScheme::kNonA) {
        if (!evidence.active_slot.empty() || evidence.virtual_ab_metadata_present ||
            !evidence.slotted_partition_bases.empty() || !evidence.available_slots.empty()) {
            return core::Result<VerifiedSlotTopology>::Failure(
                Invalid("Non-A/B topology cannot declare slots or Virtual A/B metadata."));
        }
    } else {
        std::vector<std::string> slots = evidence.available_slots;
        if (slots.empty()) slots = {"a", "b"};
        if (slots.size() < 2 || slots.size() > 4) {
            return core::Result<VerifiedSlotTopology>::Failure(
                Invalid("Slot topology must declare between two and four slots."));
        }
        std::set<std::string> unique_slots;
        for (const auto& slot : slots) {
            if (slot.size() != 1 || slot[0] < 'a' || slot[0] > 'd' ||
                !unique_slots.insert(slot).second) {
                return core::Result<VerifiedSlotTopology>::Failure(
                    Invalid("Slot suffix list is malformed or contains duplicates."));
            }
        }
        if (unique_slots.size() != slots.size() || *unique_slots.begin() != "a" ||
            *unique_slots.rbegin() != std::string(1, static_cast<char>('a' + slots.size() - 1))) {
            return core::Result<VerifiedSlotTopology>::Failure(
                Invalid("Slot suffixes must be contiguous from a."));
        }
        if (evidence.active_slot.size() != 1 ||
            unique_slots.count(evidence.active_slot) == 0) {
            return core::Result<VerifiedSlotTopology>::Failure(
                Invalid("Active slot must be one of the explicitly declared slots."));
        }
        if (evidence.scheme == SlotScheme::kAb &&
            (slots.size() != 2 || evidence.virtual_ab_metadata_present)) {
            return core::Result<VerifiedSlotTopology>::Failure(
                Invalid("Classic A/B requires exactly two slots and no Virtual A/B metadata."));
        }
        if (evidence.scheme == SlotScheme::kVirtualAb &&
            (slots.size() != 2 || !evidence.virtual_ab_metadata_present)) {
            return core::Result<VerifiedSlotTopology>::Failure(
                Invalid("Virtual A/B requires exactly two slots and metadata presence evidence."));
        }
        if (evidence.scheme == SlotScheme::kMultiSlot &&
            (slots.size() < 3 || evidence.virtual_ab_metadata_present)) {
            return core::Result<VerifiedSlotTopology>::Failure(
                Invalid("Multi-slot topology requires three or four non-Virtual-A/B slots."));
        }
    }

    std::vector<std::string> available_slots = evidence.available_slots;
    if (evidence.scheme != SlotScheme::kNonA && available_slots.empty()) {
        available_slots = {"a", "b"};
    }
    std::set<std::string> bases;
    for (const auto& base : evidence.slotted_partition_bases) {
        if (!ValidName(base) || base.size() > 123 ||
            (base.size() >= 2 && base.compare(base.size() - 2, 2, "_a") == 0) ||
            (base.size() >= 2 && base.compare(base.size() - 2, 2, "_b") == 0) ||
            (base.size() >= 2 && base.compare(base.size() - 2, 2, "_c") == 0) ||
            (base.size() >= 2 && base.compare(base.size() - 2, 2, "_d") == 0)) {
            return core::Result<VerifiedSlotTopology>::Failure(
                Invalid("Slotted partition base name is invalid or already suffixed."));
        }
        bool all_slots_present = true;
        for (const auto& slot : available_slots) {
            if (!HasPartition(catalog, base + "_" + slot)) {
                all_slots_present = false;
                break;
            }
        }
        if (!bases.insert(base).second || !all_slots_present) {
            return core::Result<VerifiedSlotTopology>::Failure(
                Denied("Each declared slotted partition must have one catalog entry for every declared slot."));
        }
    }

    std::set<std::string> group_names;
    std::set<std::string> group_members;
    for (const auto& group : evidence.groups) {
        if (!ValidName(group.name) || group.maximum_size_bytes == 0 ||
            group.members.empty() || group.members.size() > 256 ||
            !group_names.insert(group.name).second) {
            return core::Result<VerifiedSlotTopology>::Failure(
                Invalid("Dynamic partition group metadata is invalid."));
        }
        std::uint64_t total = 0;
        std::set<std::string> local_members;
        for (const auto& member : group.members) {
            if (!ValidName(member) || !local_members.insert(member).second ||
                !group_members.insert(member).second || !HasPartition(catalog, member)) {
                return core::Result<VerifiedSlotTopology>::Failure(
                    Denied("Dynamic group contains an unknown, duplicate, or multiply assigned member."));
            }
            const auto it = std::find_if(catalog.partitions.begin(), catalog.partitions.end(),
                [&](const recovery::PartitionInfo& p) { return p.logical_name == member; });
            if (it == catalog.partitions.end() ||
                it->size_bytes > group.maximum_size_bytes - total) {
                return core::Result<VerifiedSlotTopology>::Failure(
                    Denied("Dynamic group member sizes exceed the declared group capacity."));
            }
            total += it->size_bytes;
        }
    }

    return core::Result<VerifiedSlotTopology>::Success(VerifiedSlotTopology{
        evidence.scheme, evidence.active_slot, evidence.virtual_ab_metadata_present,
        evidence.slotted_partition_bases, evidence.groups, catalog.generation,
        evidence.probe_evidence_reference, available_slots});
}

}  // namespace adamz::device
