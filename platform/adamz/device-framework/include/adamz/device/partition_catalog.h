#pragma once

#include <cstdint>
#include <map>
#include <mutex>
#include <string>
#include <vector>

#include "adamz/recovery/bridge.h"

namespace adamz::device {

struct PartitionCatalogSnapshot {
    recovery::DeviceIdentity identity;
    std::uint64_t generation{0};
    std::vector<recovery::PartitionInfo> partitions;
};

// Stores evidence-backed partition metadata only. It never exposes block paths
// or grants permission to write, mount, flash, erase, or format.
class PartitionCatalog {
public:
    core::Result<bool> Replace(
        const recovery::DeviceIdentity& identity,
        const std::vector<recovery::PartitionInfo>& partitions,
        const std::string& snapshot_evidence_reference);
    core::Result<PartitionCatalogSnapshot> Snapshot() const;
    core::Result<recovery::PartitionInfo> Find(
        const std::string& logical_name) const;
    bool Clear();

private:
    mutable std::mutex mutex_;
    recovery::DeviceIdentity identity_;
    std::uint64_t generation_{0};
    std::string evidence_reference_;
    std::map<std::string, recovery::PartitionInfo> partitions_;
    bool populated_{false};
};

}  // namespace adamz::device
