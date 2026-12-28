#include "adamz/device/partition_mapping.h"

#include <cctype>
#include <map>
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
bool ValidOpaqueReference(const std::string& value) {
    if (value.empty() || value.size() > 256) return false;
    for (unsigned char c : value) {
        if (!(std::isalnum(c) || c == '_' || c == '-' || c == '.' || c == ':')) return false;
    }
    return value != "." && value != "..";
}
}  // namespace

core::Result<std::vector<VerifiedPartitionMapping>>
PartitionMappingVerifier::Verify(
    const PartitionCatalogSnapshot& catalog,
    const std::vector<PartitionMappingEvidence>& evidence) const {
    if (!catalog.identity.verified || catalog.identity.hardware_id.empty() ||
        catalog.generation == 0 || catalog.partitions.empty()) {
        return core::Result<std::vector<VerifiedPartitionMapping>>::Failure(
            Denied("A current verified partition catalog is required."));
    }
    if (evidence.empty() || evidence.size() > catalog.partitions.size()) {
        return core::Result<std::vector<VerifiedPartitionMapping>>::Failure(
            Invalid("Mapping evidence count is empty or exceeds the catalog."));
    }

    std::map<std::string, const recovery::PartitionInfo*> known;
    for (const auto& partition : catalog.partitions) {
        if (partition.logical_name.empty() ||
            !known.emplace(partition.logical_name, &partition).second) {
            return core::Result<std::vector<VerifiedPartitionMapping>>::Failure(
                Invalid("Catalog contains invalid or duplicate logical partition names."));
        }
    }

    std::set<std::string> mapped_names;
    std::set<std::string> target_references;
    std::vector<VerifiedPartitionMapping> verified;
    verified.reserve(evidence.size());
    for (const auto& item : evidence) {
        if (item.logical_name.empty() || !ValidOpaqueReference(item.opaque_target_reference) ||
            item.probe_evidence_reference.empty() ||
            item.probe_evidence_reference.size() > 256 || item.size_bytes == 0) {
            return core::Result<std::vector<VerifiedPartitionMapping>>::Failure(
                Invalid("Partition mapping evidence is incomplete or malformed."));
        }
        if (item.hardware_id != catalog.identity.hardware_id) {
            return core::Result<std::vector<VerifiedPartitionMapping>>::Failure(
                Denied("Mapping evidence belongs to a different hardware identity."));
        }
        if (item.catalog_generation != catalog.generation) {
            return core::Result<std::vector<VerifiedPartitionMapping>>::Failure(
                Denied("Mapping evidence refers to a stale partition catalog generation."));
        }
        const auto partition = known.find(item.logical_name);
        if (partition == known.end()) {
            return core::Result<std::vector<VerifiedPartitionMapping>>::Failure(
                Denied("Mapping references a partition absent from the current catalog."));
        }
        if (partition->second->size_bytes != item.size_bytes) {
            return core::Result<std::vector<VerifiedPartitionMapping>>::Failure(
                Denied("Mapped target size does not match discovered partition size."));
        }
        if (!mapped_names.insert(item.logical_name).second) {
            return core::Result<std::vector<VerifiedPartitionMapping>>::Failure(
                Invalid("A logical partition has multiple mapping records."));
        }
        if (!target_references.insert(item.opaque_target_reference).second) {
            return core::Result<std::vector<VerifiedPartitionMapping>>::Failure(
                Denied("Multiple logical partitions resolve to the same target reference."));
        }
        verified.push_back(VerifiedPartitionMapping{
            item.logical_name, item.opaque_target_reference, item.size_bytes,
            catalog.generation, item.probe_evidence_reference});
    }
    return core::Result<std::vector<VerifiedPartitionMapping>>::Success(
        std::move(verified));
}

}  // namespace adamz::device
