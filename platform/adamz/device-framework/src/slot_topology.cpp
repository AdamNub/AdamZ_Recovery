#include "adamz/device/slot_topology.h"

#include <algorithm>
#include <cctype>
#include <set>
#include <utility>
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

    if (evidence.scheme == SlotScheme::kNonA) {
        if (!evidence.active_slot.empty() || evidence.virtual_ab_metadata_present ||
            !evidence.slotted_partition_bases.empty()) {
            return core::Result<VerifiedSlotTopology>::Failure(
                Invalid("Non-A/B topology cannot declare slots or Virtual A/B metadata."));
        }
    } else {
        if (evidence.active_slot != "a" && evidence.active_slot != "b") {
            return core::Result<VerifiedSlotTopology>::Failure(
                Invalid("A/B topology requires an unambiguous active slot."));
        }
        if (evidence.scheme == SlotScheme::kAb && evidence.virtual_ab_metadata_present) {
            return core::Result<VerifiedSlotTopology>::Failure(
                Invalid("Virtual A/B metadata requires the Virtual A/B scheme."));
        }
        if (evidence.scheme == SlotScheme::kVirtualAb &&
            !evidence.virtual_ab_metadata_present) {
            return core::Result<VerifiedSlotTopology>::Failure(
                Invalid("Virtual A/B scheme requires metadata presence evidence."));
        }
    }

    std::set<std::string> bases;
    for (const auto& base : evidence.slotted_partition_bases) {
        if (!ValidName(base) || base.size() > 123 ||
            (base.size() >= 2 && base.compare(base.size() - 2, 2, "_a") == 0) ||
            (base.size() >= 2 && base.compare(base.size() - 2, 2, "_b") == 0)) {
            return core::Result<VerifiedSlotTopology>::Failure(
                Invalid("Slotted partition base name is invalid or already suffixed."));
        }
        if (!bases.insert(base).second ||
            !HasPartition(catalog, base + "_a") ||
            !HasPartition(catalog, base + "_b")) {
            return core::Result<VerifiedSlotTopology>::Failure(
                Denied("Each declared slotted partition must have unique a and b catalog entries."));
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
        evidence.probe_evidence_reference});
}

}  // namespace adamz::device
