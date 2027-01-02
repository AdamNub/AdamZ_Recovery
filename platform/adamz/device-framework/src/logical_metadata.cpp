#include "adamz/device/logical_metadata.h"

#include <algorithm>
#include <cctype>
#include <limits>
#include <set>
#include <map>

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
bool Fits(std::uint64_t start, std::uint64_t count, std::uint64_t limit) {
    return count != 0 && start <= limit && count <= limit - start;
}
}  // namespace

core::Result<VerifiedLogicalMetadata> LogicalMetadataValidator::Validate(
    const PartitionCatalogSnapshot& catalog,
    const LogicalMetadataModel& model) const {
    if (!catalog.identity.verified || catalog.identity.hardware_id.empty() ||
        catalog.generation == 0 || catalog.partitions.empty()) {
        return core::Result<VerifiedLogicalMetadata>::Failure(
            Denied("A verified current partition catalog is required."));
    }
    if (model.hardware_id != catalog.identity.hardware_id ||
        model.catalog_generation != catalog.generation) {
        return core::Result<VerifiedLogicalMetadata>::Failure(
            Denied("Logical metadata belongs to another device or stale catalog."));
    }
    if (model.source_evidence_reference.empty() ||
        model.source_evidence_reference.size() > 256) {
        return core::Result<VerifiedLogicalMetadata>::Failure(
            Invalid("Logical metadata source evidence is required."));
    }

    const auto& g = model.geometry;
    if (g.metadata_max_size == 0 || g.metadata_max_size > 16 * 1024 * 1024 || g.metadata_max_size % 512 != 0 ||
        (g.slot_count < 1 || g.slot_count > 26) ||
        (g.logical_block_size < 512 || g.logical_block_size % 512 != 0) ||
        g.primary_copy_offset != 8192ULL + static_cast<std::uint64_t>(model.metadata_slot) * g.metadata_max_size ||
        g.backup_copy_offset != 8192ULL + static_cast<std::uint64_t>(g.slot_count) * g.metadata_max_size +
            static_cast<std::uint64_t>(model.metadata_slot) * g.metadata_max_size ||
        !Fits(g.primary_copy_offset, g.metadata_max_size, g.backup_copy_offset) ||
        g.backup_copy_offset > std::numeric_limits<std::uint64_t>::max() -
                                    g.metadata_max_size) {
        return core::Result<VerifiedLogicalMetadata>::Failure(
            Invalid("Logical metadata geometry or redundant-copy bounds are invalid."));
    }
    if (model.metadata_slot >= g.slot_count) {
        return core::Result<VerifiedLogicalMetadata>::Failure(
            Invalid("Selected metadata slot is outside the declared slot count."));
    }
    if (model.block_devices.empty() || model.block_devices.size() > 32 ||
        model.groups.empty() || model.groups.size() > 256 ||
        model.partitions.size() > 4096) {
        return core::Result<VerifiedLogicalMetadata>::Failure(
            Invalid("Logical metadata table counts are outside supported bounds."));
    }

    if (g.metadata_max_size == 0 || g.slot_count == 0 ||
        g.metadata_max_size > (std::numeric_limits<std::uint64_t>::max() - 8192ULL) / 2ULL ||
        g.slot_count > (std::numeric_limits<std::uint64_t>::max() - 8192ULL) / (2ULL * g.metadata_max_size)) {
        return core::Result<VerifiedLogicalMetadata>::Failure(
            Invalid("Super metadata region calculation overflows."));
    }
    const std::uint64_t metadata_region_bytes =
        8192ULL + 2ULL * g.metadata_max_size * g.slot_count;
    const auto& metadata_device = model.block_devices.front();
    if (metadata_device.first_logical_sector > metadata_device.size_bytes / 512 ||
        metadata_device.first_logical_sector * 512 < metadata_region_bytes) {
        return core::Result<VerifiedLogicalMetadata>::Failure(
            Denied("Super metadata region overlaps logical partition allocation."));
    }

    std::set<std::string> device_names;
    for (const auto& device : model.block_devices) {
        if (!ValidName(device.name) || device.size_bytes == 0 ||
            device.first_logical_sector > device.size_bytes / 512 ||
            !device_names.insert(device.name).second) {
            return core::Result<VerifiedLogicalMetadata>::Failure(
                Invalid("Block-device table contains invalid or duplicate entries."));
        }
    }

    std::set<std::string> group_names;
    for (const auto& group : model.groups) {
        if (!ValidName(group.name) ||
            (group.maximum_size_bytes != 0 && group.maximum_size_bytes % g.logical_block_size != 0) ||
            !group_names.insert(group.name).second) {
            return core::Result<VerifiedLogicalMetadata>::Failure(
                Invalid("Logical partition group table is invalid."));
        }
    }

    std::set<std::string> partition_names;
    std::map<std::string, std::uint64_t> group_usage;
    std::map<std::string, std::vector<std::pair<std::uint64_t, std::uint64_t>>> physical_ranges;
    std::set<std::string> catalog_names;
    for (const auto& p : catalog.partitions) catalog_names.insert(p.logical_name);
    for (const auto& partition : model.partitions) {
        if (!ValidName(partition.name) || !ValidName(partition.group_name) ||
            !group_names.count(partition.group_name) ||
            !partition_names.insert(partition.name).second ||
            !catalog_names.count(partition.name) ||
            partition.extents.empty() || partition.extents.size() > 65536) {
            return core::Result<VerifiedLogicalMetadata>::Failure(
                Denied("Logical partition table contains invalid, duplicate, or uncatalogued entries."));
        }
        const auto catalog_part = std::find_if(catalog.partitions.begin(), catalog.partitions.end(),
            [&](const recovery::PartitionInfo& item) { return item.logical_name == partition.name; });
        if (catalog_part == catalog.partitions.end()) {
            return core::Result<VerifiedLogicalMetadata>::Failure(
                Denied("Logical partition is absent from the current catalog."));
        }

        std::uint64_t logical_end = 0;
        for (const auto& extent : partition.extents) {
            const std::uint64_t sectors_per_logical_block = g.logical_block_size / 512;
            if (extent.logical_sector != logical_end || extent.sector_count == 0 ||
                extent.sector_count % sectors_per_logical_block != 0 ||
                extent.sector_count > std::numeric_limits<std::uint64_t>::max() - logical_end) {
                return core::Result<VerifiedLogicalMetadata>::Failure(
                    Denied("Logical extents contain gaps, overlap, or overflow."));
            }
            if (extent.target == LogicalExtentTarget::kLinear) {
                const auto device = std::find_if(model.block_devices.begin(), model.block_devices.end(),
                    [&](const LogicalMetadataBlockDevice& item) {
                        return item.name == extent.block_device_name;
                    });
                if (device == model.block_devices.end() ||
                    !Fits(extent.physical_sector, extent.sector_count, device->size_bytes / 512) ||
                    extent.physical_sector < device->first_logical_sector ||
                    extent.physical_sector % sectors_per_logical_block != 0) {
                    return core::Result<VerifiedLogicalMetadata>::Failure(
                        Denied("Linear extent references an unknown device or exceeds device bounds."));
                }
                const auto physical_end = extent.physical_sector + extent.sector_count;
                auto& intervals = physical_ranges[device->name];
                for (const auto& interval : intervals) {
                    if (extent.physical_sector < interval.second &&
                        interval.first < physical_end) {
                        return core::Result<VerifiedLogicalMetadata>::Failure(
                            Denied("Physical extents overlap."));
                    }
                }
                intervals.emplace_back(extent.physical_sector, physical_end);
            } else if (extent.target == LogicalExtentTarget::kZero) {
                if (!extent.block_device_name.empty() || extent.physical_sector != 0) {
                    return core::Result<VerifiedLogicalMetadata>::Failure(
                        Invalid("Zero extents cannot reference a physical block device."));
                }
            } else {
                return core::Result<VerifiedLogicalMetadata>::Failure(
                    Invalid("Unknown logical extent target type."));
            }
            logical_end += extent.sector_count;
        }
        if (logical_end > std::numeric_limits<std::uint64_t>::max() / 512 ||
            logical_end * 512 != catalog_part->size_bytes) {
            return core::Result<VerifiedLogicalMetadata>::Failure(
                Denied("Logical extent size does not match the catalog partition size."));
        }
        const std::uint64_t partition_bytes = logical_end * 512;
        auto& used = group_usage[partition.group_name];
        const auto group = std::find_if(model.groups.begin(), model.groups.end(),
            [&](const LogicalMetadataGroup& item) {
                return item.name == partition.group_name;
            });
        if (group == model.groups.end() ||
            (group->maximum_size_bytes != 0 &&
             (used > group->maximum_size_bytes ||
              partition_bytes > group->maximum_size_bytes - used))) {
            return core::Result<VerifiedLogicalMetadata>::Failure(
                Denied("Logical partitions exceed their group's declared maximum size."));
        }
        if (partition_bytes > std::numeric_limits<std::uint64_t>::max() - used) {
            return core::Result<VerifiedLogicalMetadata>::Failure(
                Invalid("Group usage accounting overflows."));
        }
        used += partition_bytes;
    }

    return core::Result<VerifiedLogicalMetadata>::Success(VerifiedLogicalMetadata{
        catalog.generation, model.metadata_slot, model.block_devices, model.groups,
        model.partitions, model.source_evidence_reference, model.virtual_ab_device, model.overlays_active});
}

}  // namespace adamz::device
