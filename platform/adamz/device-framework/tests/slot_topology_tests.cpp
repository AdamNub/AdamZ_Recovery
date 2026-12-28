#include <algorithm>
#include <cassert>

#include "adamz/device/slot_topology.h"

int main() {
    using namespace adamz;
    device::PartitionCatalogSnapshot catalog;
    catalog.identity = {"Maker", "Product", "codename", "hw-1", true};
    catalog.generation = 3;
    catalog.partitions = {
        {"boot_a", 64, "raw", false, false, "e1"},
        {"boot_b", 64, "raw", false, false, "e2"},
        {"boot_c", 64, "raw", false, false, "e5"},
        {"boot_d", 64, "raw", false, false, "e6"},
        {"system", 100, "ext4", true, true, "e3"},
        {"vendor", 50, "ext4", true, true, "e4"}};

    device::SlotTopologyEvidence evidence;
    evidence.hardware_id = "hw-1";
    evidence.catalog_generation = 3;
    evidence.scheme = device::SlotScheme::kAb;
    evidence.active_slot = "a";
    evidence.slotted_partition_bases = {"boot"};
    evidence.groups = {{"default", 200, {"system", "vendor"}}};
    evidence.probe_evidence_reference = "probe:slots";
    device::SlotTopologyVerifier verifier;
    auto valid = verifier.Verify(catalog, evidence);
    assert(valid.ok());
    assert(valid.value().active_slot == "a");

    auto wrong_device = evidence;
    wrong_device.hardware_id = "hw-other";
    assert(!verifier.Verify(catalog, wrong_device).ok());

    auto stale = evidence;
    stale.catalog_generation++;
    assert(!verifier.Verify(catalog, stale).ok());

    auto no_active_slot = evidence;
    no_active_slot.active_slot.clear();
    assert(!verifier.Verify(catalog, no_active_slot).ok());

    auto missing_peer = evidence;
    missing_peer.slotted_partition_bases = {"system"};
    assert(!verifier.Verify(catalog, missing_peer).ok());

    auto invalid_non_ab = evidence;
    invalid_non_ab.scheme = device::SlotScheme::kNonA;
    assert(!verifier.Verify(catalog, invalid_non_ab).ok());

    auto three_slot = evidence;
    three_slot.scheme = device::SlotScheme::kMultiSlot;
    three_slot.active_slot = "c";
    three_slot.available_slots = {"a", "b", "c"};
    auto verified_three = verifier.Verify(catalog, three_slot);
    assert(verified_three.ok());
    assert(verified_three.value().available_slots.size() == 3);
    assert(verified_three.value().active_slot == "c");

    auto four_slot = three_slot;
    four_slot.active_slot = "d";
    four_slot.available_slots = {"a", "b", "c", "d"};
    auto verified_four = verifier.Verify(catalog, four_slot);
    assert(verified_four.ok());
    assert(verified_four.value().available_slots.size() == 4);

    auto gap_slots = three_slot;
    gap_slots.available_slots = {"a", "b", "d"};
    assert(!verifier.Verify(catalog, gap_slots).ok());

    auto duplicate_slots = three_slot;
    duplicate_slots.available_slots = {"a", "b", "b"};
    assert(!verifier.Verify(catalog, duplicate_slots).ok());

    auto reversed_slots = three_slot;
    reversed_slots.available_slots = {"b", "a", "c"};
    assert(!verifier.Verify(catalog, reversed_slots).ok());

    auto missing_c_peer_catalog = catalog;
    missing_c_peer_catalog.partitions.erase(
        std::remove_if(missing_c_peer_catalog.partitions.begin(),
                       missing_c_peer_catalog.partitions.end(),
                       [](const recovery::PartitionInfo& p) { return p.logical_name == "boot_c"; }),
        missing_c_peer_catalog.partitions.end());
    assert(!verifier.Verify(missing_c_peer_catalog, three_slot).ok());

    auto invalid_multi_virtual = three_slot;
    invalid_multi_virtual.virtual_ab_metadata_present = true;
    assert(!verifier.Verify(catalog, invalid_multi_virtual).ok());

    auto virtual_ab = evidence;
    virtual_ab.scheme = device::SlotScheme::kVirtualAb;
    virtual_ab.virtual_ab_metadata_present = true;
    assert(verifier.Verify(catalog, virtual_ab).ok());

    auto missing_virtual_metadata = virtual_ab;
    missing_virtual_metadata.virtual_ab_metadata_present = false;
    assert(!verifier.Verify(catalog, missing_virtual_metadata).ok());

    auto oversized_group = evidence;
    oversized_group.groups[0].maximum_size_bytes = 149;
    assert(!verifier.Verify(catalog, oversized_group).ok());

    auto duplicate_member = evidence;
    duplicate_member.groups[0].members = {"system", "system"};
    assert(!verifier.Verify(catalog, duplicate_member).ok());

    auto unknown_member = evidence;
    unknown_member.groups[0].members = {"product"};
    assert(!verifier.Verify(catalog, unknown_member).ok());
    return 0;
}
