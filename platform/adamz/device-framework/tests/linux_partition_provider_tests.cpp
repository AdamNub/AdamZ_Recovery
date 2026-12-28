#include <cassert>
#include <utility>

#include "adamz/device/linux_partition_provider.h"

namespace {

class FakeInventory final : public adamz::device::ILinuxSysfsInventorySource {
public:
    adamz::core::Result<adamz::device::LinuxSysfsInventory> ReadPartitionInventory() override {
        if (fail) {
            return adamz::core::Result<adamz::device::LinuxSysfsInventory>::Failure(
                {adamz::core::ErrorCode::kIoFailure, "sysfs read failed", "", true, false});
        }
        return adamz::core::Result<adamz::device::LinuxSysfsInventory>::Success(data);
    }
    bool fail{false};
    adamz::device::LinuxSysfsInventory data{
        {{"sda", "", 100000, true, "sysfs:sda"},
         {"dm-0", "system", 8388608, false, "sysfs:system"},
         {"dm-1", "vendor", 2097152, false, "sysfs:vendor"}},
        "sysfs:snapshot-1"};
};

class FakeIdentity final : public adamz::device::IVerifiedDeviceIdentitySource {
public:
    adamz::core::Result<adamz::recovery::DeviceIdentity> QueryVerifiedIdentity() override {
        if (fail) {
            return adamz::core::Result<adamz::recovery::DeviceIdentity>::Failure(
                {adamz::core::ErrorCode::kIoFailure, "identity read failed", "", true, false});
        }
        return adamz::core::Result<adamz::recovery::DeviceIdentity>::Success(value);
    }
    bool fail{false};
    adamz::recovery::DeviceIdentity value{"Maker", "Product", "device",
                                          "hardware-1", true};
};

}  // namespace

int main() {
    using namespace adamz;
    FakeInventory inventory;
    FakeIdentity identity;
    device::LinuxPartitionDiscoveryProvider provider(inventory, identity);

    auto found = provider.Discover();
    assert(found.ok());
    assert(found.value().partitions.size() == 2);  // Unnamed whole disk excluded.
    assert(found.value().partitions[0].logical_name == "system");
    assert(found.value().partitions[0].size_bytes == 8388608ULL * 512ULL);
    assert(!found.value().partitions[0].mountable);
    assert(!found.value().partitions[0].writable);
    assert(found.value().partitions[0].filesystem == "unknown");

    identity.value.verified = false;
    assert(!provider.Discover().ok());
    identity.value.verified = true;

    inventory.data.partitions.push_back(
        {"dm-2", "system", 1024, false, "sysfs:duplicate"});
    assert(!provider.Discover().ok());
    inventory.data.partitions.pop_back();

    inventory.data.partitions[1].size_512_byte_sectors = 0;
    assert(!provider.Discover().ok());
    inventory.data.partitions[1].size_512_byte_sectors = 8388608;

    inventory.data.partitions[1].partition_name = "../system";
    assert(!provider.Discover().ok());
    inventory.data.partitions[1].partition_name = "system";

    inventory.fail = true;
    assert(!provider.Discover().ok());
    return 0;
}
