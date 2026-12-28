#include <algorithm>
#include <array>
#include <cassert>
#include <cstdint>
#include <cstring>
#include <vector>

#include "adamz/device/boringssl_sha256_provider.h"
#include "adamz/device/logical_metadata.h"

namespace {
using adamz::device::BoringSslSha256Provider;

void Put16(std::vector<std::uint8_t>& b, std::size_t o, std::uint16_t v) {
    b[o] = static_cast<std::uint8_t>(v);
    b[o + 1] = static_cast<std::uint8_t>(v >> 8);
}
void Put32(std::vector<std::uint8_t>& b, std::size_t o, std::uint32_t v) {
    for (int i = 0; i < 4; ++i) b[o + i] = static_cast<std::uint8_t>(v >> (8 * i));
}
void Put64(std::vector<std::uint8_t>& b, std::size_t o, std::uint64_t v) {
    for (int i = 0; i < 8; ++i) b[o + i] = static_cast<std::uint8_t>(v >> (8 * i));
}
void PutName(std::vector<std::uint8_t>& b, std::size_t o, const char* s) {
    for (std::size_t i = 0; s[i] != '\0'; ++i) b[o + i] = static_cast<std::uint8_t>(s[i]);
}
bool HashRange(const BoringSslSha256Provider& sha, const std::vector<std::uint8_t>& b,
               std::size_t offset, std::size_t size, std::array<std::uint8_t, 32>* digest) {
    return sha.Digest(b.data() + offset, size, digest);
}
void Seal(BoringSslSha256Provider& sha, std::vector<std::uint8_t>* b) {
    constexpr std::size_t kGeometrySize = 52;
    for (const std::size_t offset : {std::size_t(0), std::size_t(4096)}) {
        std::vector<std::uint8_t> geometry(b->begin() + offset, b->begin() + offset + kGeometrySize);
        std::fill(geometry.begin() + 8, geometry.begin() + 40, 0);
        std::array<std::uint8_t, 32> digest{};
        assert(sha.Digest(geometry.data(), geometry.size(), &digest));
        std::copy(digest.begin(), digest.end(), b->begin() + offset + 8);
    }

    constexpr std::size_t kHeader = 8192;
    constexpr std::size_t kHeaderSize = 128;
    constexpr std::size_t kTableOffset = kHeader + kHeaderSize;
    constexpr std::size_t kTableSize = 188;
    std::array<std::uint8_t, 32> table_digest{};
    assert(HashRange(sha, *b, kTableOffset, kTableSize, &table_digest));
    std::copy(table_digest.begin(), table_digest.end(), b->begin() + kHeader + 48);

    std::vector<std::uint8_t> header(b->begin() + kHeader, b->begin() + kHeader + kHeaderSize);
    std::fill(header.begin() + 12, header.begin() + 44, 0);
    std::array<std::uint8_t, 32> header_digest{};
    assert(sha.Digest(header.data(), header.size(), &header_digest));
    std::copy(header_digest.begin(), header_digest.end(), b->begin() + kHeader + 12);
}

std::vector<std::uint8_t> MakeSuperImage(BoringSslSha256Provider& sha) {
    std::vector<std::uint8_t> b(16384, 0);
    for (const std::size_t o : {std::size_t(0), std::size_t(4096)}) {
        Put32(b, o, 0x616c4467); Put32(b, o + 4, 52);
        Put32(b, o + 40, 4096); Put32(b, o + 44, 1); Put32(b, o + 48, 512);
    }

    constexpr std::size_t h = 8192;
    Put32(b, h, 0x414c5030); Put16(b, h + 4, 10); Put16(b, h + 6, 0);
    Put32(b, h + 8, 128); Put32(b, h + 44, 188);
    Put32(b, h + 80, 0); Put32(b, h + 84, 1); Put32(b, h + 88, 52);
    Put32(b, h + 92, 52); Put32(b, h + 96, 1); Put32(b, h + 100, 24);
    Put32(b, h + 104, 76); Put32(b, h + 108, 1); Put32(b, h + 112, 48);
    Put32(b, h + 116, 124); Put32(b, h + 120, 1); Put32(b, h + 124, 64);

    const std::size_t t = h + 128;
    PutName(b, t, "system"); Put32(b, t + 36, 0);
    Put32(b, t + 40, 0); Put32(b, t + 44, 1); Put32(b, t + 48, 0);
    Put64(b, t + 52, 8); Put32(b, t + 60, 0);
    Put64(b, t + 64, 32); Put32(b, t + 72, 0);
    PutName(b, t + 76, "default"); Put32(b, t + 112, 0);
    Put64(b, t + 116, 8192);
    Put64(b, t + 124, 32); Put32(b, t + 132, 512);
    Put32(b, t + 136, 0); Put64(b, t + 140, 1024 * 1024);
    PutName(b, t + 148, "super"); Put32(b, t + 184, 0);

    Seal(sha, &b);
    std::copy(b.begin() + 8192, b.begin() + 12288, b.begin() + 12288);
    return b;
}
std::vector<std::uint8_t> MakeSuperImageV12(BoringSslSha256Provider& sha) {
    auto b = MakeSuperImage(sha);
    constexpr std::size_t kHeader = 8192;
    constexpr std::size_t kOldTables = kHeader + 128;
    constexpr std::size_t kNewTables = kHeader + 256;
    constexpr std::size_t kTableSize = 188;
    std::vector<std::uint8_t> tables(b.begin() + kOldTables, b.begin() + kOldTables + kTableSize);
    std::fill(b.begin() + kHeader + 128, b.begin() + kHeader + 256, 0);
    std::copy(tables.begin(), tables.end(), b.begin() + kNewTables);
    Put16(b, kHeader + 6, 2);
    Put32(b, kHeader + 8, 256);
    Put32(b, kHeader + 128, 3);  // Virtual A/B device and overlays-active flags.

    std::array<std::uint8_t, 32> table_digest{};
    assert(sha.Digest(b.data() + kNewTables, kTableSize, &table_digest));
    std::copy(table_digest.begin(), table_digest.end(), b.begin() + kHeader + 48);

    std::vector<std::uint8_t> header(b.begin() + kHeader, b.begin() + kHeader + 256);
    std::fill(header.begin() + 12, header.begin() + 44, 0);
    std::array<std::uint8_t, 32> header_digest{};
    assert(sha.Digest(header.data(), header.size(), &header_digest));
    std::copy(header_digest.begin(), header_digest.end(), b.begin() + kHeader + 12);
    std::copy(b.begin() + 8192, b.begin() + 12288, b.begin() + 12288);
    return b;
}
}  // namespace

int main() {
    BoringSslSha256Provider sha;
    constexpr std::uint8_t kAbc[] = {'a', 'b', 'c'};
    const std::array<std::uint8_t, 32> expected = {
        0xba,0x78,0x16,0xbf,0x8f,0x01,0xcf,0xea,0x41,0x41,0x40,0xde,0x5d,0xae,0x22,0x23,
        0xb0,0x03,0x61,0xa3,0x96,0x17,0x7a,0x9c,0xb4,0x10,0xff,0x61,0xf2,0x00,0x15,0xad
    };
    std::array<std::uint8_t, 32> actual{};
    assert(sha.Digest(kAbc, sizeof(kAbc), &actual));
    assert(actual == expected);
    assert(!sha.Digest(nullptr, 1, &actual));
    assert(!sha.Digest(kAbc, sizeof(kAbc), nullptr));

    auto image = MakeSuperImage(sha);
    adamz::device::LogicalMetadataDecoder decoder;
    auto decoded = decoder.Decode(image, "fixture-hardware", 7, 0, "fixture:super", sha);
    assert(decoded.ok());
    assert(decoded.value().partitions.size() == 1);
    assert(decoded.value().partitions.front().name == "system");

    adamz::device::PartitionCatalogSnapshot catalog;
    catalog.identity = {"Fixture", "FixtureDevice", "fixture", "fixture-hardware", true};
    catalog.generation = 7;
    catalog.partitions = {{"system", 4096, "ext4", true, true, "fixture:catalog"}};
    assert(adamz::device::LogicalMetadataValidator().Validate(catalog, decoded.value()).ok());

    auto image_v12 = MakeSuperImageV12(sha);
    auto decoded_v12 = decoder.Decode(image_v12, "fixture-hardware", 7, 0, "fixture:super-v12", sha);
    assert(decoded_v12.ok());
    assert(decoded_v12.value().virtual_ab_device);
    assert(decoded_v12.value().overlays_active);

    auto damaged_geometry = image;
    damaged_geometry[8] ^= 0x01;
    assert(decoder.Decode(damaged_geometry, "fixture-hardware", 7, 0, "fixture:super", sha).ok());

    auto damaged_header = image;
    damaged_header[8192 + 12] ^= 0x01;
    assert(decoder.Decode(damaged_header, "fixture-hardware", 7, 0, "fixture:super", sha).ok());

    auto damaged_tables = image;
    damaged_tables[8192 + 128 + 52] ^= 0x01;
    assert(decoder.Decode(damaged_tables, "fixture-hardware", 7, 0, "fixture:super", sha).ok());
    damaged_tables[12288 + 128 + 52] ^= 0x01;
    assert(!decoder.Decode(damaged_tables, "fixture-hardware", 7, 0, "fixture:super", sha).ok());
    return 0;
}
