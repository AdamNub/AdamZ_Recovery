#include <cassert>
#include <string>
#include <utility>
#include <vector>

#include "adamz/device/device_inspection.h"

namespace {
using namespace adamz;

class Partitions final : public device::IPartitionDiscoveryProvider {
public:
    core::Result<device::PartitionDiscoveryEvidence> Discover() override {
        return core::Result<device::PartitionDiscoveryEvidence>::Success({
            {"Maker", "Product", "codename", "hardware-1", true},
            {{"system", 4096, "ext4", true, false, "partition:system"},
             {"userdata", 8192, "f2fs", true, false, "partition:userdata"}},
            "snapshot:1"});
    }
};

class Mappings final : public device::IPartitionMappingEvidenceSource {
public:
    core::Result<std::vector<device::PartitionMappingEvidence>> ReadMappings(
        const device::PartitionCatalogSnapshot& snapshot) override {
        std::vector<device::PartitionMappingEvidence> result;
        for (const auto& partition : snapshot.partitions) {
            result.push_back({partition.logical_name, snapshot.identity.hardware_id,
                "opaque:" + partition.logical_name, partition.size_bytes,
                snapshot.generation, "mapping:" + partition.logical_name});
        }
        return core::Result<std::vector<device::PartitionMappingEvidence>>::Success(
            std::move(result));
    }
};

class Topology final : public device::ISlotTopologyEvidenceSource {
public:
    core::Result<device::SlotTopologyEvidence> DiscoverTopology(
        const device::PartitionCatalogSnapshot& snapshot) override {
        device::SlotTopologyEvidence evidence;
        evidence.hardware_id = snapshot.identity.hardware_id;
        evidence.catalog_generation = snapshot.generation;
        evidence.scheme = device::SlotScheme::kNonA;
        evidence.probe_evidence_reference = "topology:non-a";
        return core::Result<device::SlotTopologyEvidence>::Success(std::move(evidence));
    }
};
}  // namespace

int main() {
    device::PartitionCatalog catalog;
    Partitions partitions;
    device::PartitionDiscoveryService partition_service(partitions, catalog);
    Mappings mappings;
    Topology topology;
    device::VerifiedDeviceDiscoveryService discovery(
        partition_service, mappings, topology);
    device::DeviceInspectionService inspection(discovery);

    auto report = inspection.Inspect();
    assert(report.ok());
    assert(report.value().identity_verified);
    assert(report.value().hardware_id == "hardware-1");
    assert(report.value().catalog_generation != 0);
    assert(report.value().slot_scheme == device::SlotScheme::kNonA);
    assert(report.value().partitions.size() == 2);
    assert(report.value().partitions[0].logical_name == "system");
    assert(report.value().partitions[0].size_bytes == 4096);
    assert(!report.value().partitions[0].writable);
    assert(!report.value().compatibility.destructive_operations_permitted);

    // Repeated inspection must refresh the catalog generation.
    auto second = inspection.Inspect();
    assert(second.ok());
    assert(second.value().catalog_generation > report.value().catalog_generation);
    return 0;
}
