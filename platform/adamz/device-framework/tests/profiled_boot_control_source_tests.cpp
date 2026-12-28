#include <cassert>
#include <cstdint>
#include <string>
#include <vector>

#include "adamz/device/profiled_boot_control_source.h"

namespace {
using namespace adamz::device;

class FakeReader final : public IReadOnlyPartitionRegionReader {
public:
    core::Result<std::vector<std::uint8_t>> Read(
        const std::string& target, std::uint64_t offset,
        std::uint32_t length) override {
        ++calls;
        last_target = target;
        last_offset = offset;
        last_length = length;
        if (fail) {
            return core::Result<std::vector<std::uint8_t>>::Failure(
                {core::ErrorCode::kIoFailure, "fixture read failure", "fixture", false, false});
        }
        auto result = bytes;
        if (short_read && !result.empty()) result.pop_back();
        return core::Result<std::vector<std::uint8_t>>::Success(std::move(result));
    }
    std::vector<std::uint8_t> bytes = std::vector<std::uint8_t>(kBootloaderControlV1Size, 0x5a);
    int calls{0};
    bool fail{false};
    bool short_read{false};
    std::string last_target;
    std::uint64_t last_offset{0};
    std::uint32_t last_length{0};
};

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
BootControlRegionProfile Profile() {
    return {"hw-1", "profile:device-1", "misc", 2048,
            static_cast<std::uint32_t>(kBootloaderControlV1Size), "profile-region-evidence"};
}
}  // namespace

int main() {
    auto catalog = Catalog();
    FakeReader reader;
    ProfiledBootControlMetadataSource source(catalog, {Mapping()}, Profile(), reader);
    auto result = source.ReadBootControlMetadata();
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
    ProfiledBootControlMetadataSource stale(catalog, {stale_mapping}, Profile(), untouched);
    assert(!stale.ReadBootControlMetadata().ok() && untouched.calls == 0);

    auto wrong_profile = Profile();
    wrong_profile.hardware_id = "other";
    ProfiledBootControlMetadataSource wrong(catalog, {Mapping()}, wrong_profile, untouched);
    assert(!wrong.ReadBootControlMetadata().ok() && untouched.calls == 0);

    auto out_of_bounds = Profile();
    out_of_bounds.byte_offset = 4090;
    ProfiledBootControlMetadataSource bounds(catalog, {Mapping()}, out_of_bounds, untouched);
    assert(!bounds.ReadBootControlMetadata().ok() && untouched.calls == 0);

    auto wrong_size = Profile();
    wrong_size.byte_length = 64;
    ProfiledBootControlMetadataSource size(catalog, {Mapping()}, wrong_size, untouched);
    assert(!size.ReadBootControlMetadata().ok() && untouched.calls == 0);

    FakeReader short_reader;
    short_reader.short_read = true;
    ProfiledBootControlMetadataSource short_source(catalog, {Mapping()}, Profile(), short_reader);
    assert(!short_source.ReadBootControlMetadata().ok());

    FakeReader failed_reader;
    failed_reader.fail = true;
    ProfiledBootControlMetadataSource failed(catalog, {Mapping()}, Profile(), failed_reader);
    assert(!failed.ReadBootControlMetadata().ok());
    return 0;
}
