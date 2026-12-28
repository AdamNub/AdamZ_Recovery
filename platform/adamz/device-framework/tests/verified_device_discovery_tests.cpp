#include <cassert>
#include <cstdint>
#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "adamz/device/verified_device_discovery.h"

namespace {

using namespace adamz;

std::uint32_t Crc32(const std::vector<std::uint8_t>& bytes, std::size_t length) {
    std::uint32_t crc = 0xffffffffU;
    for (std::size_t i = 0; i < length; ++i) {
        crc ^= bytes[i];
        for (unsigned bit = 0; bit < 8; ++bit) {
            const std::uint32_t mask = 0U - (crc & 1U);
            crc = (crc >> 1) ^ (0xedb88320U & mask);
        }
    }
    return crc ^ 0xffffffffU;
}

void PutLe32(std::vector<std::uint8_t>& bytes, std::size_t offset,
             std::uint32_t value) {
    for (unsigned i = 0; i < 4; ++i) {
        bytes[offset + i] = static_cast<std::uint8_t>(value >> (8 * i));
    }
}

std::vector<std::uint8_t> ValidBootControl() {
    std::vector<std::uint8_t> bytes(device::kBootloaderControlV1Size, 0);
    bytes[0] = '_'; bytes[1] = 'a';
    PutLe32(bytes, 4, 0x42414342);
    bytes[8] = 1; bytes[9] = 2;
    bytes[12] = static_cast<std::uint8_t>(15 | (3 << 4) | 0x80);
    PutLe32(bytes, 28, Crc32(bytes, 28));
    return bytes;
}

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
        {"system_b", 4096, "unknown", false, false, "system-b"},
        {"misc", 4096, "raw", false, false, "misc"}};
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
        if (on_generation) on_generation(snapshot.generation);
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
    std::function<void(std::uint64_t)> on_generation;
};

class FakeBootControlSource final : public device::IBootControlMetadataSource {
public:
    core::Result<device::BootControlMetadataEvidence> ReadBootControlMetadata(\n        const device::PartitionCatalogSnapshot& catalog,\n        const std::vector<device::VerifiedPartitionMapping>& mappings) override {
        if (fail) {
            return core::Result<device::BootControlMetadataEvidence>::Failure(
                {core::ErrorCode::kIoFailure, "boot-control read failed", "fake", false, false});
        }
        return core::Result<device::BootControlMetadataEvidence>::Success(
            {catalog.identity.hardware_id, catalog.generation, "misc", 0, ValidBootControl(),\n             mappings.empty() ? "missing-mapping" : "fixture:boot-control"});
    }
    std::uint64_t generation{0};
    bool fail{false};
};

}  // namespace

int main() {
    device::PartitionCatalog catalog;
    FakePartitionProvider partition_provider;
    device::PartitionDiscoveryService partition_discovery(partition_provider, catalog);
    FakeMappingSource mappings;
    FakeTopologySource topology(catalog);
    FakeBootControlSource boot_control;

    // A/B discovery must not succeed if its boot-control source is absent.
    device::VerifiedDeviceDiscoveryService without_boot_control(
        partition_discovery, mappings, topology);
    assert(!without_boot_control.Discover().ok());

    device::VerifiedDeviceDiscoveryService service(
        partition_discovery, mappings, topology, &boot_control);
    topology.on_generation = [&](std::uint64_t generation) {
        boot_control.generation = generation;
    };
    auto discovered = service.Discover();
    assert(discovered.ok());
    assert(discovered.value().catalog.identity.hardware_id == "hw-1");
    assert(discovered.value().mappings.size() == 3);
    assert(discovered.value().topology.scheme == device::SlotScheme::kAb);
    assert(discovered.value().topology.catalog_generation ==
           discovered.value().catalog.generation);
    assert(discovered.value().boot_control.has_value());
    assert(discovered.value().boot_control->metadata.active_slot == "a");

    boot_control.fail = true;
    assert(!service.Discover().ok());
    boot_control.fail = false;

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
