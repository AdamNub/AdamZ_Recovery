#include <cassert>

#include "adamz/device/partition_catalog.h"

int main() {
    using namespace adamz;
    device::PartitionCatalog catalog;
    recovery::DeviceIdentity identity{
        "Maker", "Product", "codename", "hardware-1", true};
    recovery::PartitionInfo boot{
        "boot", 64 * 1024 * 1024, "raw", false, false, "probe:boot"};
    recovery::PartitionInfo system{
        "system", 4ULL * 1024 * 1024 * 1024, "ext4", true, false, "probe:system"};

    assert(!catalog.Replace(identity, {boot, system}, "").ok());
    auto unverified = identity;
    unverified.verified = false;
    assert(!catalog.Replace(unverified, {boot}, "probe:snapshot").ok());

    assert(catalog.Replace(identity, {boot, system}, "probe:snapshot-1").ok());
    auto snapshot = catalog.Snapshot();
    assert(snapshot.ok());
    assert(snapshot.value().generation == 1);
    assert(snapshot.value().partitions.size() == 2);
    assert(catalog.Find("system").ok());
    assert(!catalog.Find("../system").ok());
    assert(!catalog.Find("/dev/block/by-name/system").ok());

    assert(!catalog.Replace(identity, {boot, boot}, "probe:duplicate").ok());
    auto other = identity;
    other.hardware_id = "hardware-2";
    assert(!catalog.Replace(other, {boot}, "probe:other-device").ok());

    auto invalid = boot;
    invalid.writable = true;
    assert(!catalog.Replace(identity, {invalid}, "probe:invalid").ok());

    assert(catalog.Clear());
    assert(!catalog.Snapshot().ok());
    return 0;
}
