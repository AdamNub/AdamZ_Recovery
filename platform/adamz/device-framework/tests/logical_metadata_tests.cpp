#include <cassert>

#include "adamz/device/logical_metadata.h"

int main() {
    using namespace adamz;
    device::PartitionCatalogSnapshot catalog;
    catalog.identity = {"Maker", "Product", "codename", "hw-1", true};
    catalog.generation = 4;
    catalog.partitions = {
        {"system", 4096, "ext4", true, true, "p1"},
        {"vendor", 2048, "ext4", true, true, "p2"}};

    device::LogicalMetadataModel model;
    model.hardware_id = "hw-1";
    model.catalog_generation = 4;
    model.metadata_slot = 0;
    model.geometry = {4096, 1, 512, 8192, 12288};
    model.block_devices = {{"super", 1024 * 1024, 32}};
    model.groups = {{"default", 16384}};
    model.partitions = {
        {"system", "default", 0, {{0, 8, device::LogicalExtentTarget::kLinear, "super", 32}}},
        {"vendor", "default", 0, {{0, 4, device::LogicalExtentTarget::kLinear, "super", 40}}}};
    model.source_evidence_reference = "liblp:decoded:1";

    device::LogicalMetadataValidator validator;
    assert(validator.Validate(catalog, model).ok());

    auto stale = model;
    stale.catalog_generation++;
    assert(!validator.Validate(catalog, stale).ok());

    auto wrong_device = model;
    wrong_device.hardware_id = "other";
    assert(!validator.Validate(catalog, wrong_device).ok());

    auto bad_slot = model;
    bad_slot.metadata_slot = 2;
    assert(!validator.Validate(catalog, bad_slot).ok());

    auto bad_geometry = model;
    bad_geometry.geometry.logical_block_size = 768;
    assert(!validator.Validate(catalog, bad_geometry).ok());

    auto metadata_overlap = model;
    metadata_overlap.block_devices[0].first_logical_sector = 31;
    assert(!validator.Validate(catalog, metadata_overlap).ok());

    auto misaligned_extent = model;
    misaligned_extent.geometry.logical_block_size = 1024;
    misaligned_extent.partitions[0].extents[0].physical_sector = 33;
    assert(!validator.Validate(catalog, misaligned_extent).ok());

    auto duplicate_group = model;
    duplicate_group.groups.push_back({"default", 4096});
    assert(!validator.Validate(catalog, duplicate_group).ok());

    auto unknown_group = model;
    unknown_group.partitions[0].group_name = "missing";
    assert(!validator.Validate(catalog, unknown_group).ok());

    auto out_of_bounds = model;
    out_of_bounds.partitions[0].extents[0].physical_sector = 999999;
    assert(!validator.Validate(catalog, out_of_bounds).ok());

    auto gap = model;
    gap.partitions[0].extents[0].logical_sector = 1;
    assert(!validator.Validate(catalog, gap).ok());

    auto size_mismatch = model;
    size_mismatch.partitions[0].extents[0].sector_count = 7;
    assert(!validator.Validate(catalog, size_mismatch).ok());

    auto uncatalogued = model;
    uncatalogued.partitions.push_back({"product", "default", 0, {{0, 1, device::LogicalExtentTarget::kLinear, "super", 40}}});
    assert(!validator.Validate(catalog, uncatalogued).ok());

    auto overflow_meta = model;
    overflow_meta.geometry.metadata_max_size = 0xFFFFFFFFFFFFFFFFULL;
    overflow_meta.geometry.slot_count = 4;
    assert(!validator.Validate(catalog, overflow_meta).ok());
    return 0;
}
