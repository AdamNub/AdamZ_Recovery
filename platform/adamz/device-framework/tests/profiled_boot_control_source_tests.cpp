#include <cassert>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "adamz/device/profiled_boot_control_source.h"
#include "adamz/device/signed_profile_bundle.h"

namespace {
using namespace adamz::device;

class FakeReader final : public IReadOnlyPartitionRegionReader {
public:
    adamz::core::Result<std::vector<std::uint8_t>> Read(
        const std::string& target, std::uint64_t offset,
        std::uint32_t length) override {
        ++calls;
        last_target = target;
        last_offset = offset;
        last_length = length;
        if (fail) {
            return adamz::core::Result<std::vector<std::uint8_t>>::Failure(
                {adamz::core::ErrorCode::kIoFailure, "fixture read failure", "fixture", false, false});
        }
        auto result = bytes;
        if (short_read && !result.empty()) result.pop_back();
        return adamz::core::Result<std::vector<std::uint8_t>>::Success(std::move(result));
    }
    std::vector<std::uint8_t> bytes = std::vector<std::uint8_t>(kBootloaderControlV1Size, 0x5a);
    int calls{0};
    bool fail{false};
    bool short_read{false};
    std::string last_target;
    std::uint64_t last_offset{0};
    std::uint32_t last_length{0};
};

class AcceptFixtureSignature final : public IEd25519SignatureVerifier {
public:
    bool Verify(const std::vector<std::uint8_t>&,
                const std::vector<std::uint8_t>&,
                const std::vector<std::uint8_t>& signature) const override {
        return signature == std::vector<std::uint8_t>(64, 0x5a);
    }
};

void U16(std::vector<std::uint8_t>* out, std::uint16_t value) {
    out->push_back(static_cast<std::uint8_t>(value >> 8));
    out->push_back(static_cast<std::uint8_t>(value & 0xff));
}
void Field(std::vector<std::uint8_t>* out, const char* value) {
    std::size_t size = 0;
    while (value[size] != '\0') ++size;
    U16(out, static_cast<std::uint16_t>(size));
    out->insert(out->end(), value, value + size);
}
VerifiedDeviceProfilePayload AuthenticatedProfile(std::uint16_t version = 2) {
    std::vector<std::uint8_t> bytes{
        'A','Z','P','F',0,static_cast<std::uint8_t>(version),0,1};
    const char* fields[] = {
        "vendor,board-x", "Example Phone", "Acme", "Example Phone",
        "boardx", "soc-x1", "Acme", "Example Phone", "boardx",
        "hw-1", "profile:device-1"
    };
    for (const char* field : fields) Field(&bytes, field);
    if (version == 2) {
        Field(&bytes, "misc");
        Field(&bytes, "2048");
        Field(&bytes, "32");
        Field(&bytes, "profile-region-evidence");
    }
    AcceptFixtureSignature crypto;
    SignedDeviceProfileBundleVerifier verifier(
        crypto, {{"fixture-key", std::vector<std::uint8_t>(32, 0x11), false}});
    auto result = verifier.Verify(
        {"fixture-key", bytes, std::vector<std::uint8_t>(64, 0x5a)});
    assert(result.ok());
    return std::move(result.value());
}

PartitionCatalogSnapshot Catalog() {
    PartitionCatalogSnapshot value;
    value.identity = {"Maker", "Product", "device", "hw-1", true};
    value.generation = 9;
    value.partitions = {{"misc", 4096, "raw", false, false, "part-evidence"}};
    return value;
}
VerifiedPartitionMapping Mapping() {
    return {"misc", "opaque-target-1", 4096, 9, "mapping-evidence"};
}
}  // namespace

int main() {
    auto catalog = Catalog();
    auto authenticated = AuthenticatedProfile();
    FakeReader reader;
    ProfiledBootControlMetadataSource source(
        authenticated, "profile:device-1", reader);
    auto result = source.ReadBootControlMetadata(catalog, {Mapping()});
    assert(result.ok());
    assert(result.value().hardware_id == "hw-1");
    assert(result.value().catalog_generation == 9);
    assert(result.value().source_partition == "misc");
    assert(result.value().byte_offset == 2048);
    assert(result.value().bytes.size() == kBootloaderControlV1Size);
    assert(reader.calls == 1 && reader.last_target == "opaque-target-1");
    assert(reader.last_offset == 2048 && reader.last_length == 32);

    auto stale_mapping = Mapping();
    stale_mapping.catalog_generation = 8;
    FakeReader untouched;
    ProfiledBootControlMetadataSource stale(
        authenticated, "profile:device-1", untouched);
    assert(!stale.ReadBootControlMetadata(catalog, {stale_mapping}).ok() && untouched.calls == 0);

    ProfiledBootControlMetadataSource wrong_profile(
        authenticated, "profile:other", untouched);
    assert(!wrong_profile.ReadBootControlMetadata(catalog, {Mapping()}).ok() && untouched.calls == 0);

    auto wrong_catalog = catalog;
    wrong_catalog.identity.hardware_id = "other-hw";
    ProfiledBootControlMetadataSource wrong_hardware(
        authenticated, "profile:device-1", untouched);
    assert(!wrong_hardware.ReadBootControlMetadata(wrong_catalog, {Mapping()}).ok() && untouched.calls == 0);

    auto v1 = AuthenticatedProfile(1);
    ProfiledBootControlMetadataSource unsigned_region(
        v1, "profile:device-1", untouched);
    assert(!unsigned_region.ReadBootControlMetadata(catalog, {Mapping()}).ok() && untouched.calls == 0);

    FakeReader short_reader;
    short_reader.short_read = true;
    ProfiledBootControlMetadataSource short_source(
        authenticated, "profile:device-1", short_reader);
    assert(!short_source.ReadBootControlMetadata(catalog, {Mapping()}).ok());

    FakeReader failed_reader;
    failed_reader.fail = true;
    ProfiledBootControlMetadataSource failed(
        authenticated, "profile:device-1", failed_reader);
    assert(!failed.ReadBootControlMetadata(catalog, {Mapping()}).ok());
    return 0;
}
