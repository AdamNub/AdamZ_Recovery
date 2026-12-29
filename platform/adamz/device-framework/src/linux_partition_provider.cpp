#include "adamz/device/linux_partition_provider.h"

#include <limits>
#include <set>
#include <utility>

namespace adamz::device {
namespace {

core::Error InvalidInventory(const std::string& message) {
    return {core::ErrorCode::kPreconditionFailed, message,
            "linux-sysfs-inventory", false, false};
}

bool IsSafeLogicalName(const std::string& value) {
    if (value.empty() || value.size() > 128 || value == "." || value == "..") {
        return false;
    }
    for (unsigned char ch : value) {
        const bool allowed = (ch >= 'a' && ch <= 'z') ||
                             (ch >= 'A' && ch <= 'Z') ||
                             (ch >= '0' && ch <= '9') ||
                             ch == '_' || ch == '-' || ch == '.';
        if (!allowed) return false;
    }
    return true;
}

}  // namespace

core::Result<PartitionDiscoveryEvidence> LinuxPartitionDiscoveryProvider::Discover() {
    // Establish that a live kernel inventory is available before consulting
    // the independent identity source. Missing sysfs must fail closed without
    // triggering identity/profile work or allowing cached identity to stand in.
    auto inventory = inventory_.ReadPartitionInventory();
    if (!inventory.ok()) {
        return core::Result<PartitionDiscoveryEvidence>::Failure(inventory.error());
    }
    if (inventory.value().snapshot_evidence_reference.empty()) {
        return core::Result<PartitionDiscoveryEvidence>::Failure(
            InvalidInventory("Linux inventory is missing snapshot evidence"));
    }

    auto identity = identity_.QueryVerifiedIdentity();
    if (!identity.ok()) {
        return core::Result<PartitionDiscoveryEvidence>::Failure(identity.error());
    }
    if (!identity.value().verified || identity.value().manufacturer.empty() ||
        identity.value().product.empty() || identity.value().codename.empty() ||
        identity.value().hardware_id.empty()) {
        return core::Result<PartitionDiscoveryEvidence>::Failure(
            {core::ErrorCode::kDeviceIdentityMismatch,
             "Independent identity source did not return a complete verified identity",
             "linux-sysfs-identity", false, false});
    }

    PartitionDiscoveryEvidence result;
    result.identity = identity.value();
    result.snapshot_evidence_reference = inventory.value().snapshot_evidence_reference;
    std::set<std::string> logical_names;
    for (const auto& item : inventory.value().partitions) {
        // Whole disks and partitions without PARTNAME are intentionally omitted:
        // a kernel device name is not a stable Android logical partition name.
        if (item.partition_name.empty()) continue;
        if (!IsSafeLogicalName(item.partition_name) ||
            item.kernel_name.empty() || item.kernel_name.size() > 128 ||
            item.evidence_reference.empty() || item.size_512_byte_sectors == 0) {
            return core::Result<PartitionDiscoveryEvidence>::Failure(
                InvalidInventory("Linux partition record is incomplete or malformed"));
        }
        if (!logical_names.insert(item.partition_name).second) {
            return core::Result<PartitionDiscoveryEvidence>::Failure(
                InvalidInventory("Duplicate PARTNAME in Linux partition inventory"));
        }
        if (item.size_512_byte_sectors >
            std::numeric_limits<std::uint64_t>::max() / 512ULL) {
            return core::Result<PartitionDiscoveryEvidence>::Failure(
                InvalidInventory("Linux partition size overflows byte conversion"));
        }

        recovery::PartitionInfo partition;
        partition.logical_name = item.partition_name;
        partition.size_bytes = item.size_512_byte_sectors * 512ULL;
        partition.filesystem = "unknown";
        partition.mountable = false;
        partition.writable = false;
        partition.evidence_reference = item.evidence_reference;
        result.partitions.push_back(std::move(partition));
    }

    if (result.partitions.empty()) {
        return core::Result<PartitionDiscoveryEvidence>::Failure(
            InvalidInventory("No named Android partitions were present in Linux inventory"));
    }
    return core::Result<PartitionDiscoveryEvidence>::Success(std::move(result));
}

}  // namespace adamz::device
