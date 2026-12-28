#include "adamz/device/partition_catalog.h"

#include <cctype>
#include <set>
#include <utility>

namespace adamz::device {
namespace {
core::Error Invalid(const std::string& message) {
    return core::Error{core::ErrorCode::kInvalidArgument, message, "", false, false};
}
core::Error Denied(const std::string& message) {
    return core::Error{core::ErrorCode::kDeviceIdentityMismatch, message, "", false, false};
}
core::Error Missing(const std::string& message) {
    return core::Error{core::ErrorCode::kTargetNotFound, message, "", false, false};
}
bool ValidToken(const std::string& value) {
    if (value.empty() || value.size() > 128) return false;
    for (unsigned char c : value) {
        if (!(std::isalnum(c) || c == '_' || c == '-' || c == '.')) return false;
    }
    return value != "." && value != "..";
}
bool ValidIdentity(const recovery::DeviceIdentity& identity) {
    return identity.verified && !identity.manufacturer.empty() &&
        !identity.product.empty() && !identity.codename.empty() &&
        !identity.hardware_id.empty();
}
}  // namespace

core::Result<bool> PartitionCatalog::Replace(
    const recovery::DeviceIdentity& identity,
    const std::vector<recovery::PartitionInfo>& partitions,
    const std::string& snapshot_evidence_reference) {
    if (!ValidIdentity(identity)) {
        return core::Result<bool>::Failure(
            Denied("Partition discovery requires a verified, complete device identity."));
    }
    if (snapshot_evidence_reference.empty() ||
        snapshot_evidence_reference.size() > 256 || partitions.empty() ||
        partitions.size() > 1024) {
        return core::Result<bool>::Failure(
            Invalid("Partition snapshot evidence or partition count is invalid."));
    }

    std::map<std::string, recovery::PartitionInfo> candidate;
    for (const auto& partition : partitions) {
        if (!ValidToken(partition.logical_name) || partition.size_bytes == 0 ||
            partition.filesystem.empty() || partition.filesystem.size() > 64 ||
            partition.evidence_reference.empty() ||
            partition.evidence_reference.size() > 256) {
            return core::Result<bool>::Failure(
                Invalid("Partition metadata is incomplete or contains an invalid logical identifier."));
        }
        if (partition.writable && !partition.mountable) {
            return core::Result<bool>::Failure(
                Invalid("A non-mountable partition cannot be advertised as writable."));
        }
        if (!candidate.emplace(partition.logical_name, partition).second) {
            return core::Result<bool>::Failure(
                Invalid("Partition snapshot contains duplicate logical names."));
        }
    }

    std::lock_guard<std::mutex> lock(mutex_);
    if (populated_ && identity_.hardware_id != identity.hardware_id) {
        return core::Result<bool>::Failure(
            Denied("A different hardware identity cannot replace the active partition catalog."));
    }
    partitions_ = std::move(candidate);
    identity_ = identity;
    evidence_reference_ = snapshot_evidence_reference;
    ++generation_;
    populated_ = true;
    return core::Result<bool>::Success(true);
}

core::Result<PartitionCatalogSnapshot> PartitionCatalog::Snapshot() const {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!populated_) {
        return core::Result<PartitionCatalogSnapshot>::Failure(
            Missing("No partition discovery snapshot is available."));
    }
    PartitionCatalogSnapshot result;
    result.identity = identity_;
    result.generation = generation_;
    result.partitions.reserve(partitions_.size());
    for (const auto& item : partitions_) result.partitions.push_back(item.second);
    return core::Result<PartitionCatalogSnapshot>::Success(std::move(result));
}

core::Result<recovery::PartitionInfo> PartitionCatalog::Find(
    const std::string& logical_name) const {
    if (!ValidToken(logical_name)) {
        return core::Result<recovery::PartitionInfo>::Failure(
            Invalid("Partition lookup requires a valid logical name."));
    }
    std::lock_guard<std::mutex> lock(mutex_);
    const auto found = partitions_.find(logical_name);
    if (!populated_ || found == partitions_.end()) {
        return core::Result<recovery::PartitionInfo>::Failure(
            Missing("Logical partition was not discovered."));
    }
    return core::Result<recovery::PartitionInfo>::Success(found->second);
}

bool PartitionCatalog::Clear() {
    std::lock_guard<std::mutex> lock(mutex_);
    const bool had_data = populated_;
    partitions_.clear();
    identity_ = {};
    evidence_reference_.clear();
    populated_ = false;
    return had_data;
}

}  // namespace adamz::device
