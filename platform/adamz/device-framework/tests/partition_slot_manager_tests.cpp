#include <cassert>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "adamz/device/partition_slot_manager.h"

namespace {
using namespace adamz;

class Partitions final : public device::IPartitionDiscoveryProvider {
public:
    core::Result<device::PartitionDiscoveryEvidence> Discover() override {
        return core::Result<device::PartitionDiscoveryEvidence>::Success({
            {"Maker", "Product", "codename", "hardware-1", true},
            {{"boot_a", 4096, "raw", false, false, "p:boot_a"},
             {"boot_b", 4096, "raw", false, false, "p:boot_b"},
             {"userdata", 8192, "f2fs", true, false, "p:userdata"}},
            "snapshot:fixture"});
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
        evidence.scheme = device::SlotScheme::kAb;
        evidence.active_slot = "a";
        evidence.slotted_partition_bases = {"boot"};
        evidence.probe_evidence_reference = "topology:fixture";
        return core::Result<device::SlotTopologyEvidence>::Success(std::move(evidence));
    }
};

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

std::vector<std::uint8_t> BootControl() {
    std::vector<std::uint8_t> bytes(device::kBootloaderControlV1Size, 0);
    bytes[0] = '_'; bytes[1] = 'a';
    bytes[4] = 0x42; bytes[5] = 0x43; bytes[6] = 0x41; bytes[7] = 0x42;
    bytes[8] = 1; bytes[9] = 2;
    bytes[12] = static_cast<std::uint8_t>(15 | (3 << 4) | 0x80);
    const auto crc = Crc32(bytes, 28);
    for (unsigned i = 0; i < 4; ++i) bytes[28 + i] = static_cast<std::uint8_t>(crc >> (8 * i));
    return bytes;
}

class BootControlSource final : public device::IBootControlMetadataSource {
public:
    core::Result<device::BootControlMetadataEvidence> ReadBootControlMetadata(
        const device::PartitionCatalogSnapshot& snapshot,
        const std::vector<device::VerifiedPartitionMapping>& mappings) override {
        return core::Result<device::BootControlMetadataEvidence>::Success({
            snapshot.identity.hardware_id, snapshot.generation, "userdata", 0,
            BootControl(), mappings.empty() ? "" : "boot-control:fixture"});
    }
};
}  // namespace

int main() {
    device::PartitionCatalog catalog;
    Partitions partitions;
    device::PartitionDiscoveryService partition_service(partitions, catalog);
    Mappings mappings;
    Topology topology;
    BootControlSource boot_control;
    device::VerifiedDeviceDiscoveryService discovery(
        partition_service, mappings, topology, &boot_control);
    device::PartitionSlotManager manager(discovery);

    auto inventory = manager.Inspect();
    assert(inventory.ok());
    assert(inventory.value().slot_scheme == device::SlotScheme::kAb);
    assert(inventory.value().active_slot == "a");
    assert(inventory.value().available_slots.size() == 2);
    assert(inventory.value().partitions.size() == 3);
    for (const auto& partition : inventory.value().partitions) {
        assert(partition.mapping_verified);
    }

    auto active = manager.ResolveTarget("boot", std::string("a"));
    assert(active.ok());
    assert(active.value().logical_name == "boot_a");
    assert(active.value().slot == std::optional<std::string>("a"));
    assert(active.value().opaque_target_reference == "opaque:boot_a");

    auto inactive = manager.ResolveTarget("boot", std::string("b"));
    assert(inactive.ok());
    assert(inactive.value().logical_name == "boot_b");
    assert(inactive.value().slot == std::optional<std::string>("b"));

    assert(!manager.ResolveTarget("boot").ok());
    assert(!manager.ResolveTarget("boot", std::string("c")).ok());
    assert(!manager.ResolveTarget("userdata", std::string("a")).ok());
    assert(!manager.ResolveTarget("missing").ok());

    auto refreshed = manager.Inspect();
    assert(refreshed.ok());
    assert(refreshed.value().catalog_generation >
           inventory.value().catalog_generation);
    return 0;
}
