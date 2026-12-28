#include <cassert>
#include <string>
#include <vector>

#include "adamz/device/compatibility_assessment.h"

namespace {

using namespace adamz;

device::VerifiedDeviceDiscovery MakeDiscovery() {
    device::VerifiedDeviceDiscovery value;
    value.catalog.identity = {"Maker", "Product", "device", "hardware-1", true};
    value.catalog.generation = 7;
    value.catalog.partitions = {
        {"boot_a", 4096, "raw", false, false, "partition:boot-a"},
        {"boot_b", 4096, "raw", false, false, "partition:boot-b"}};
    value.mappings = {
        {"boot_a", "opaque:boot-a", 4096, 7, "mapping:boot-a"},
        {"boot_b", "opaque:boot-b", 4096, 7, "mapping:boot-b"}};
    value.topology.scheme = device::SlotScheme::kAb;
    value.topology.active_slot = "a";
    value.topology.available_slots = {"a", "b"};
    value.topology.slotted_partition_bases = {"boot"};
    value.topology.catalog_generation = 7;
    value.topology.verification_evidence_reference = "topology:verified";
    device::ParsedBootControlMetadata parsed;
    parsed.active_slot = "a";
    parsed.slot_count = 2;
    value.boot_control = device::VerifiedBootControlMetadata{
        parsed, "hardware-1", 7, "misc", 0, "boot-control:verified"};
    return value;
}

const device::CapabilityAssessment* Find(
    const device::DeviceCompatibilityAssessment& report,
    const std::string& id) {
    for (const auto& item : report.capabilities) {
        if (item.capability_id == id) return &item;
    }
    return nullptr;
}

}  // namespace

int main() {
    device::DeviceCompatibilityAssessor assessor;
    auto discovery = MakeDiscovery();
    auto result = assessor.Assess(discovery);
    assert(result.ok());
    assert(result.value().identity_verified);
    assert(!result.value().destructive_operations_permitted);
    assert(Find(result.value(), "device.identity")->readiness ==
           device::CapabilityReadiness::kReadyReadOnly);
    assert(Find(result.value(), "partition.mapping.read_only")->readiness ==
           device::CapabilityReadiness::kReadyReadOnly);
    assert(Find(result.value(), "boot_control.read_only")->readiness ==
           device::CapabilityReadiness::kReadyReadOnly);
    assert(Find(result.value(), "partition.flash")->readiness ==
           device::CapabilityReadiness::kBlocked);

    discovery.boot_control.reset();
    auto missing_boot = assessor.Assess(discovery);
    assert(missing_boot.ok());
    assert(Find(missing_boot.value(), "boot_control.read_only")->readiness ==
           device::CapabilityReadiness::kBlocked);

    discovery = MakeDiscovery();
    discovery.mappings.pop_back();
    auto incomplete_mapping = assessor.Assess(discovery);
    assert(incomplete_mapping.ok());
    assert(Find(incomplete_mapping.value(), "partition.mapping.read_only")->readiness ==
           device::CapabilityReadiness::kUnknown);

    discovery = MakeDiscovery();
    discovery.boot_control->metadata.active_slot = "b";
    assert(!assessor.Assess(discovery).ok());

    discovery = MakeDiscovery();
    discovery.topology.catalog_generation = 6;
    assert(!assessor.Assess(discovery).ok());

    discovery = MakeDiscovery();
    discovery.catalog.partitions.push_back(discovery.catalog.partitions.front());
    assert(!assessor.Assess(discovery).ok());
    return 0;
}
