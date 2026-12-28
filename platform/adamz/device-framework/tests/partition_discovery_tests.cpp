#include <cassert>
#include <utility>

#include "adamz/device/partition_discovery.h"

namespace {
class FakeProvider final : public adamz::device::IPartitionDiscoveryProvider {
public:
    adamz::core::Result<adamz::device::PartitionDiscoveryEvidence> Discover() override {
        if (fail) {
            return adamz::core::Result<adamz::device::PartitionDiscoveryEvidence>::Failure(
                {adamz::core::ErrorCode::kIoFailure, "probe failed", "", true, false});
        }
        return adamz::core::Result<adamz::device::PartitionDiscoveryEvidence>::Success(data);
    }
    bool fail{false};
    adamz::device::PartitionDiscoveryEvidence data{
        {"Maker", "Product", "codename", "hardware-1", true},
        {{"boot", 64 * 1024 * 1024, "raw", false, false, "probe:boot"},
         {"system", 4ULL * 1024 * 1024 * 1024, "ext4", true, false, "probe:system"}},
        "probe:snapshot-1"};
};
}  // namespace

int main() {
    using namespace adamz;
    device::PartitionCatalog catalog;
    FakeProvider provider;
    device::PartitionDiscoveryService service(provider, catalog);

    auto first = service.Refresh();
    assert(first.ok());
    assert(first.value().generation == 1);
    assert(first.value().partitions.size() == 2);

    provider.fail = true;
    assert(!service.Refresh().ok());
    auto unchanged = catalog.Snapshot();
    assert(unchanged.ok());
    assert(unchanged.value().generation == 1);

    provider.fail = false;
    provider.data.identity.hardware_id = "hardware-2";
    assert(!service.Refresh().ok());
    unchanged = catalog.Snapshot();
    assert(unchanged.ok());
    assert(unchanged.value().identity.hardware_id == "hardware-1");

    provider.data.identity.hardware_id = "hardware-1";
    provider.data.partitions[1].size_bytes = 0;
    assert(!service.Refresh().ok());
    unchanged = catalog.Snapshot();
    assert(unchanged.ok());
    assert(unchanged.value().generation == 1);
    return 0;
}
