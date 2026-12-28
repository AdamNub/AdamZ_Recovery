#include <cassert>
#include <string>
#include <vector>

#include "adamz/device/verified_device_discovery.h"

namespace {

using namespace adamz;

class FakePartitionProvider final : public device::IPartitionDiscoveryProvider {
public:
    core::Result<device::PartitionDiscoveryEvidence> Discover() override {
        if (fail) {
            return core::Result<device::PartitionDiscoveryEvidence>::Failure(
                {core::ErrorCode::kIoFailure, "partition probe failed", "fake", false, false});
        }
        return core::Result<device::PartitionDiscoveryEvidence>::Success(
            {identity, partitions, "snapshot:fixture"});
    }

    recovery::DeviceIdentity identity{"Maker", "Product", "device", "hw-1", true};
    std::vector<recovery::PartitionInfo> partitions{
        {"system_a", 4096, "unknown", false, false, "system-a"},
        {"system_b", 4096, "unknown", false, false, "system-b"}};
    bool fail{false};
};

class FakeMappingSource final : public device::IPartitionMappingEvidenceSource {
public:
    core::Result<std::vector<device::PartitionMappingEvidence>> ReadMappings(
        const device::PartitionCatalogSnapshot& catalog) override {
        if (fail) {
            return core::Result<std::vector<device::PartitionMappingEvidence>>::Failure(
                {core::ErrorCode::kIoFailure, "mapping probe failed", "fake", false, false});
        }
        std::vector<device::PartitionMappingEvidence> result;
        for (const auto& partition : catalog.partitions) {
            result.push_back({partition.logical_name, catalog.identity.hardware_id,
                "opaque:" + partition.logical_name, partition.size_bytes,
                catalog.generation, "mapping:" + partition.logical_name});
        }
        return core::Result<std::vector<device::PartitionMappingEvidence>>::Success(
            std::move(result));
    }
    bool fail{false};
};

class FakeTopologySource final : public device::ISlotTopologyEvidenceSource {
public:
    explicit FakeTopologySource(device::PartitionCatalog& catalog) : catalog_(catalog) {}

    core::Result<device::SlotTopologyEvidence> DiscoverTopology(
        const device::PartitionCatalogSnapshot& snapshot) override {
        if (fail) {
            return core::Result<device::SlotTopologyEvidence>::Failure(
                {core::ErrorCode::kIoFailure, "topology probe failed", "fake", false, false});
        }
        if (mutate_catalog) {
            recovery::PartitionInfo replacement{
                "system_a", 4096, "unknown", false, false, "replacement"};
            assert(catalog_.Replace(snapshot.identity, {replacement}, "changed").ok());
        }
        device::SlotTopologyEvidence evidence;
        evidence.hardware_id = snapshot.identity.hardware_id;
        evidence.catalog_generation = snapshot.generation;
        evidence.scheme = device::SlotScheme::kAb;
        evidence.active_slot = "a";
        evidence.slotted_partition_bases = {"system"};
        evidence.probe_evidence_reference = "topology:fixture";
        return core::Result<device::SlotTopologyEvidence>::Success(std::move(evidence));
    }

    device::PartitionCatalog& catalog_;
    bool fail{false};
    bool mutate_catalog{false};
};

}  // namespace

int main() {
    device::PartitionCatalog catalog;
    FakePartitionProvider partition_provider;
    device::PartitionDiscoveryService partition_discovery(partition_provider, catalog);
    FakeMappingSource mappings;
    FakeTopologySource topology(catalog);
    device::VerifiedDeviceDiscoveryService service(
        partition_discovery, mappings, topology);

    auto discovered = service.Discover();
    assert(discovered.ok());
    assert(discovered.value().catalog.identity.hardware_id == "hw-1");
    assert(discovered.value().mappings.size() == 2);
    assert(discovered.value().topology.scheme == device::SlotScheme::kAb);
    assert(discovered.value().topology.catalog_generation ==
           discovered.value().catalog.generation);

    mappings.fail = true;
    assert(!service.Discover().ok());
    mappings.fail = false;

    topology.fail = true;
    assert(!service.Discover().ok());
    topology.fail = false;

    topology.mutate_catalog = true;
    assert(!service.Discover().ok());

    partition_provider.fail = true;
    assert(!service.Discover().ok());
    return 0;
}
