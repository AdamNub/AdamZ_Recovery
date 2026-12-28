#include <cassert>

#include "adamz/device/partition_mapping.h"

int main() {
    using namespace adamz;
    device::PartitionCatalog catalog;
    recovery::DeviceIdentity identity{"Maker", "Product", "codename", "hw-1", true};
    recovery::PartitionInfo boot{"boot", 64, "raw", false, false, "catalog:boot"};
    recovery::PartitionInfo system{"system", 4096, "ext4", true, false, "catalog:system"};
    assert(catalog.Replace(identity, {boot, system}, "catalog:snapshot").ok());
    const auto snapshot = catalog.Snapshot();
    assert(snapshot.ok());

    device::PartitionMappingVerifier verifier;
    std::vector<device::PartitionMappingEvidence> mappings{
        {"boot", "hw-1", "target:001", 64, snapshot.value().generation, "probe:001"},
        {"system", "hw-1", "target:002", 4096, snapshot.value().generation, "probe:002"}};
    auto result = verifier.Verify(snapshot.value(), mappings);
    assert(result.ok());
    assert(result.value().size() == 2);

    auto wrong_device = mappings;
    wrong_device[0].hardware_id = "hw-other";
    assert(!verifier.Verify(snapshot.value(), wrong_device).ok());

    auto stale = mappings;
    stale[0].catalog_generation++;
    assert(!verifier.Verify(snapshot.value(), stale).ok());

    auto wrong_size = mappings;
    wrong_size[1].size_bytes++;
    assert(!verifier.Verify(snapshot.value(), wrong_size).ok());

    auto ambiguous = mappings;
    ambiguous[1].opaque_target_reference = ambiguous[0].opaque_target_reference;
    assert(!verifier.Verify(snapshot.value(), ambiguous).ok());

    auto duplicate_name = mappings;
    duplicate_name[1].logical_name = "boot";
    assert(!verifier.Verify(snapshot.value(), duplicate_name).ok());

    auto unknown = mappings;
    unknown[0].logical_name = "recovery_unknown";
    assert(!verifier.Verify(snapshot.value(), unknown).ok());

    auto path_like = mappings;
    path_like[0].opaque_target_reference = "/dev/block/by-name/boot";
    assert(!verifier.Verify(snapshot.value(), path_like).ok());
    return 0;
}
