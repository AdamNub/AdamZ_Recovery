#include <cassert>
#include <cstdint>
#include <vector>

#include "adamz/device/boot_control_metadata.h"

namespace {
using namespace adamz::device;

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

std::vector<std::uint8_t> MakeRecord(char active = 'a') {
    std::vector<std::uint8_t> bytes(kBootloaderControlV1Size, 0);
    bytes[0] = '_';
    bytes[1] = static_cast<std::uint8_t>(active);
    PutLe32(bytes, 4, 0x42414342);
    bytes[8] = 1;
    bytes[9] = 2;
    bytes[10] = 0;
    const std::size_t active_offset = active == 'a' ? 12 : 20;
    bytes[active_offset] = 15;
    bytes[active_offset + 1] = 3;
    bytes[active_offset + 2] = 1;
    PutLe32(bytes, 52, Crc32(bytes, 52));
    return bytes;
}

class FakeSource final : public IBootControlMetadataSource {
public:
    core::Result<BootControlMetadataEvidence> ReadBootControlMetadata() override {
        return core::Result<BootControlMetadataEvidence>::Success(evidence);
    }
    BootControlMetadataEvidence evidence{
        "hw-1", 5, "misc", 2048, MakeRecord(), "fixture:boot-control"};
};

PartitionCatalogSnapshot MakeCatalog() {
    PartitionCatalogSnapshot catalog;
    catalog.identity = {"Maker", "Product", "device", "hw-1", true};
    catalog.generation = 5;
    catalog.partitions = {
        {"boot_a", 64 * 1024 * 1024, "raw", false, false, "p1"},
        {"boot_b", 64 * 1024 * 1024, "raw", false, false, "p2"},
        {"misc", 4 * 1024 * 1024, "raw", false, false, "p3"}};
    return catalog;
}

VerifiedSlotTopology MakeTopology() {
    return {SlotScheme::kAb, "a", false, {"boot"}, {}, 5, "fixture:topology"};
}
}  // namespace

int main() {
    auto record = MakeRecord();
    auto parsed = ParseBootloaderControlV1(record);
    assert(parsed.ok());
    assert(parsed.value().active_slot == "a");
    assert(parsed.value().slot_count == 2);
    assert(parsed.value().slots[0].successful_boot);

    auto bad_crc = record;
    bad_crc[12] ^= 1;
    assert(!ParseBootloaderControlV1(bad_crc).ok());

    auto truncated = record;
    truncated.pop_back();
    assert(!ParseBootloaderControlV1(truncated).ok());

    auto bad_magic = record;
    bad_magic[4] ^= 1;
    assert(!ParseBootloaderControlV1(bad_magic).ok());

    auto bad_reserved = record;
    bad_reserved[16] = 1;
    PutLe32(bad_reserved, 52, Crc32(bad_reserved, 52));
    assert(!ParseBootloaderControlV1(bad_reserved).ok());

    auto unbootable = record;
    unbootable[12] = 0;
    PutLe32(unbootable, 52, Crc32(unbootable, 52));
    assert(!ParseBootloaderControlV1(unbootable).ok());

    auto catalog = MakeCatalog();
    auto topology = MakeTopology();
    FakeSource source;
    BootControlMetadataDiscovery discovery;
    auto verified = discovery.Discover(catalog, topology, source);
    assert(verified.ok());
    assert(verified.value().source_partition == "misc");

    source.evidence.bytes = MakeRecord('b');
    assert(!discovery.Discover(catalog, topology, source).ok());

    source.evidence.bytes = MakeRecord();
    source.evidence.hardware_id = "other";
    assert(!discovery.Discover(catalog, topology, source).ok());

    source.evidence.hardware_id = "hw-1";
    source.evidence.catalog_generation = 4;
    assert(!discovery.Discover(catalog, topology, source).ok());

    source.evidence.catalog_generation = 5;
    source.evidence.byte_offset = 4 * 1024 * 1024 - 20;
    assert(!discovery.Discover(catalog, topology, source).ok());

    source.evidence.byte_offset = 2048;
    source.evidence.source_partition = "not-present";
    assert(!discovery.Discover(catalog, topology, source).ok());
    return 0;
}
