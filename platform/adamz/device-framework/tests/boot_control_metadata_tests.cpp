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
void PutLe32(std::vector<std::uint8_t>& bytes, std::size_t offset, std::uint32_t value) {
    for (unsigned i = 0; i < 4; ++i) bytes[offset + i] = static_cast<std::uint8_t>(value >> (8 * i));
}
std::vector<std::uint8_t> MakeRecord(char active = 'a', std::uint8_t declared_slots = 0) {
    std::vector<std::uint8_t> bytes(kBootloaderControlV1Size, 0);
    bytes[0] = '_'; bytes[1] = static_cast<std::uint8_t>(active);
    PutLe32(bytes, 4, 0x42414342);
    bytes[8] = 1; bytes[9] = declared_slots == 0 ? 2 : declared_slots;
    const std::size_t slot_offset = 12 + static_cast<std::size_t>(active - 'a') * 2;
    if (declared_slots == 0 && active >= 'c') bytes[9] = 4;
    bytes[slot_offset] = static_cast<std::uint8_t>(15 | (3 << 4) | 0x80);
    PutLe32(bytes, 28, Crc32(bytes, 28));
    return bytes;
}
class FakeSource final : public IBootControlMetadataSource {
public:
    adamz::core::Result<BootControlMetadataEvidence> ReadBootControlMetadata(
        const PartitionCatalogSnapshot&,
        const std::vector<VerifiedPartitionMapping>&) override {
        return adamz::core::Result<BootControlMetadataEvidence>::Success(evidence);
    }
    BootControlMetadataEvidence evidence{"hw-1", 5, "misc", 2048, MakeRecord(), "fixture:boot-control"};
};
PartitionCatalogSnapshot MakeCatalog() {
    PartitionCatalogSnapshot c;
    c.identity = {"Maker", "Product", "device", "hw-1", true}; c.generation = 5;
    c.partitions = {{"boot_a", 64 * 1024 * 1024, "raw", false, false, "p1"},
                    {"boot_b", 64 * 1024 * 1024, "raw", false, false, "p2"},
                    {"boot_c", 64 * 1024 * 1024, "raw", false, false, "p4"},
                    {"boot_d", 64 * 1024 * 1024, "raw", false, false, "p5"},
                    {"misc", 4 * 1024 * 1024, "raw", false, false, "p3"}};
    return c;
}
VerifiedSlotTopology MakeTopology() {
    return {SlotScheme::kAb, "a", false, {"boot"}, {}, 5, "fixture:topology", {"a", "b"}};
}
}  // namespace

int main() {
    auto bytes = MakeRecord();
    assert(bytes[28] == 0x9a && bytes[29] == 0xf3 &&
           bytes[30] == 0x67 && bytes[31] == 0xfc);
    auto parsed = ParseBootloaderControlV1(bytes);
    assert(parsed.ok() && parsed.value().active_slot == "a");
    assert(parsed.value().slot_count == 2 && parsed.value().slots[0].successful_boot);
    assert(parsed.value().recovery_tries_remaining == 0);
    auto successful_no_tries = bytes;
    successful_no_tries[12] = 0x8f;
    PutLe32(successful_no_tries, 28, Crc32(successful_no_tries, 28));
    assert(ParseBootloaderControlV1(successful_no_tries).ok());
    auto three_slot = ParseBootloaderControlV1(MakeRecord('c', 3));
    assert(three_slot.ok() && three_slot.value().slot_count == 3);
    auto four_slot = ParseBootloaderControlV1(MakeRecord('c', 4));
    assert(four_slot.ok() && four_slot.value().active_slot == "c" && four_slot.value().slot_count == 4);

    auto bad_crc = bytes; bad_crc[12] ^= 1;
    assert(!ParseBootloaderControlV1(bad_crc).ok());
    auto truncated = bytes; truncated.pop_back();
    assert(!ParseBootloaderControlV1(truncated).ok());
    auto bad_magic = bytes; bad_magic[4] ^= 1;
    assert(!ParseBootloaderControlV1(bad_magic).ok());
    auto bad_suffix = bytes; bad_suffix[0] = 'x';
    assert(!ParseBootloaderControlV1(bad_suffix).ok());
    auto one_slot = bytes; one_slot[9] = 1;
    PutLe32(one_slot, 28, Crc32(one_slot, 28));
    assert(!ParseBootloaderControlV1(one_slot).ok());
    auto reserved_count_bits = bytes; reserved_count_bits[9] |= 0x80;
    PutLe32(reserved_count_bits, 28, Crc32(reserved_count_bits, 28));
    assert(!ParseBootloaderControlV1(reserved_count_bits).ok());
    auto bad_reserved = bytes; bad_reserved[13] = 0x02;
    PutLe32(bad_reserved, 28, Crc32(bad_reserved, 28));
    assert(!ParseBootloaderControlV1(bad_reserved).ok());
    auto unbootable = bytes; unbootable[12] = 0x30;
    PutLe32(unbootable, 28, Crc32(unbootable, 28));
    assert(!ParseBootloaderControlV1(unbootable).ok());

    auto catalog = MakeCatalog(); auto topology = MakeTopology();
    FakeSource source; BootControlMetadataDiscovery discovery;
    auto verified = discovery.Discover(catalog, topology, {}, source);
    assert(verified.ok() && verified.value().source_partition == "misc");

    auto three_topology = topology;
    three_topology.scheme = SlotScheme::kMultiSlot;
    three_topology.active_slot = "c";
    three_topology.available_slots = {"a", "b", "c"};
    source.evidence.bytes = MakeRecord('c', 3);
    auto three_verified = discovery.Discover(catalog, three_topology, {}, source);
    assert(three_verified.ok() && three_verified.value().metadata.slot_count == 3);

    auto multi_topology = topology;
    multi_topology.scheme = SlotScheme::kMultiSlot;
    multi_topology.active_slot = "c";
    multi_topology.available_slots = {"a", "b", "c", "d"};
    source.evidence.bytes = MakeRecord('c', 4);
    auto multi_verified = discovery.Discover(catalog, multi_topology, {}, source);
    assert(multi_verified.ok() && multi_verified.value().metadata.slot_count == 4);

    source.evidence.bytes = MakeRecord('b');
    assert(!discovery.Discover(catalog, topology, {}, source).ok());
    source.evidence.bytes = MakeRecord('c');
    assert(!discovery.Discover(catalog, topology, {}, source).ok());
    source.evidence.bytes = MakeRecord(); source.evidence.hardware_id = "other";
    assert(!discovery.Discover(catalog, topology, {}, source).ok());
    source.evidence.hardware_id = "hw-1"; source.evidence.catalog_generation = 4;
    assert(!discovery.Discover(catalog, topology, {}, source).ok());
    source.evidence.catalog_generation = 5;
    source.evidence.byte_offset = 4 * 1024 * 1024 - 20;
    assert(!discovery.Discover(catalog, topology, {}, source).ok());
    source.evidence.byte_offset = 2048; source.evidence.source_partition = "not-present";
    assert(!discovery.Discover(catalog, topology, {}, source).ok());
    return 0;
}
