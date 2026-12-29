#include <algorithm>
#include <cassert>
#include <fstream>
#include <string>
#include <sys/stat.h>
#include <unistd.h>

#include "adamz/device/linux_block_mapping_probe.h"

namespace {

class FakeBlockNodeInspector final
    : public adamz::device::IBlockDeviceNodeInspector {
public:
    adamz::core::Result<adamz::device::BlockDeviceNodeIdentity> Inspect(
        const std::string& path) override {
        ++calls;
        if (path.size() >= 4 && path.compare(path.size() - 4, 4, "dm-0") == 0) {
            return adamz::core::Result<adamz::device::BlockDeviceNodeIdentity>::Success(
                {is_block_device, dm_major, dm_minor});
        }
        if (path.size() >= 4 && path.compare(path.size() - 4, 4, "sda1") == 0) {
            return adamz::core::Result<adamz::device::BlockDeviceNodeIdentity>::Success(
                {is_block_device, sda_major, sda_minor});
        }
        return adamz::core::Result<adamz::device::BlockDeviceNodeIdentity>::Failure(
            {adamz::core::ErrorCode::kIoFailure, "unexpected test node",
             "fake-node-inspector", false, false});
    }
    bool is_block_device{true};
    std::uint32_t dm_major{253};
    std::uint32_t dm_minor{0};
    std::uint32_t sda_major{8};
    std::uint32_t sda_minor{1};
    int calls{0};
};

void MakeDirectory(const std::string& path) {
    assert(mkdir(path.c_str(), 0700) == 0);
}

void WriteFile(const std::string& path, const std::string& value) {
    std::ofstream file(path);
    assert(file.good());
    file << value;
}

void WriteBlockAttributes(const std::string& path, const std::string& dev,
                          const std::string& size, const std::string& uevent) {
    WriteFile(path + "/dev", dev + "\n");
    WriteFile(path + "/size", size + "\n");
    WriteFile(path + "/uevent", uevent);
}

}  // namespace

int main() {
    char temporary[] = "/tmp/adamz-map-XXXXXX";
    char* created = mkdtemp(temporary);
    assert(created != nullptr);
    const std::string root = created;

    // Device-mapper logical partition at the /sys/block top level.
    MakeDirectory(root + "/dm-0");
    MakeDirectory(root + "/dm-0/dm");
    WriteBlockAttributes(root + "/dm-0", "253:0", "8",
                         "MAJOR=253\nMINOR=0\nDEVNAME=dm-0\n");
    WriteFile(root + "/dm-0/dm/name", "system_a\n");

    // Physical disk with a kernel-style symlink to its partition directory.
    MakeDirectory(root + "/sda");
    MakeDirectory(root + "/sda/holders");  // Must not be mistaken for a partition.
    const std::string partition_target = root + "-partition-sda1";
    MakeDirectory(partition_target);
    WriteBlockAttributes(root + "/sda", "8:0", "16",
                         "MAJOR=8\nMINOR=0\nDEVNAME=sda\n");
    WriteBlockAttributes(partition_target, "8:1", "8",
                         "MAJOR=8\nMINOR=1\nDEVNAME=sda1\nPARTNAME=vendor_a\n");
    WriteFile(partition_target + "/partition", "1\n");
    assert(symlink(partition_target.c_str(),
                   (root + "/sda/sda1").c_str()) == 0);

    adamz::device::PartitionCatalog catalog;
    adamz::recovery::DeviceIdentity identity{
        "Maker", "Product", "code", "hw", true};
    adamz::recovery::PartitionInfo system{
        "system_a", 4096, "unknown", false, false, "e"};
    adamz::recovery::PartitionInfo vendor{
        "vendor_a", 4096, "unknown", false, false, "e"};
    assert(catalog.Replace(identity, {system, vendor}, "snapshot").ok());

    auto snapshot = catalog.Snapshot();
    assert(snapshot.ok());

    FakeBlockNodeInspector node_inspector;
    adamz::device::PosixLinuxBlockMappingProbe probe(
        root, "/fixture/dev/block", &node_inspector);
    auto raw = probe.ReadMappings(snapshot.value());
    assert(raw.ok() && raw.value().size() == 2);

    adamz::device::PartitionMappingVerifier verifier;
    auto verified = verifier.Verify(snapshot.value(), raw.value());
    assert(verified.ok() && verified.value().size() == 2);

    bool found_dm = false;
    bool found_partition = false;
    for (const auto& mapping : verified.value()) {
        auto target = probe.ResolveVerifiedMapping(mapping);
        assert(target.ok());
        if (mapping.logical_name == "system_a") {
            found_dm = true;
            assert(target.value().canonical_device_node == "/fixture/dev/block/dm-0");
            assert(target.value().expected_major == 253);
            assert(target.value().expected_minor == 0);
        } else if (mapping.logical_name == "vendor_a") {
            found_partition = true;
            assert(target.value().canonical_device_node == "/fixture/dev/block/sda1");
            assert(target.value().expected_major == 8);
            assert(target.value().expected_minor == 1);
        }
    }
    assert(found_dm && found_partition);
    assert(node_inspector.calls == 2);

    // A node with the right pathname but wrong kernel device number is denied.
    node_inspector.sda_minor = 9;
    const auto vendor_mapping = std::find_if(
        verified.value().begin(), verified.value().end(),
        [](const auto& item) { return item.logical_name == "vendor_a"; });
    assert(vendor_mapping != verified.value().end());
    assert(!probe.ResolveVerifiedMapping(*vendor_mapping).ok());
    node_inspector.sda_minor = 1;

    // A regular file or symlink target is never accepted as a block device.
    node_inspector.is_block_device = false;
    assert(!probe.ResolveVerifiedMapping(*vendor_mapping).ok());
    node_inspector.is_block_device = true;

    const auto system_mapping = std::find_if(
        verified.value().begin(), verified.value().end(),
        [](const auto& item) { return item.logical_name == "system_a"; });
    assert(system_mapping != verified.value().end());

    auto stale = *system_mapping;
    ++stale.catalog_generation;
    assert(!probe.ResolveVerifiedMapping(stale).ok());

    WriteFile(root + "/dm-0/size", "9\n");
    assert(!probe.ResolveVerifiedMapping(*system_mapping).ok());

    unlink((root + "/sda/sda1").c_str());
    unlink((partition_target + "/dev").c_str());
    unlink((partition_target + "/size").c_str());
    unlink((partition_target + "/uevent").c_str());
    unlink((partition_target + "/partition").c_str());
    rmdir(partition_target.c_str());
    unlink((root + "/dm-0/dev").c_str());
    unlink((root + "/dm-0/size").c_str());
    unlink((root + "/dm-0/uevent").c_str());
    unlink((root + "/dm-0/dm/name").c_str());
    rmdir((root + "/dm-0/dm").c_str());
    rmdir((root + "/dm-0").c_str());
    rmdir((root + "/sda/holders").c_str());
    unlink((root + "/sda/dev").c_str());
    unlink((root + "/sda/size").c_str());
    unlink((root + "/sda/uevent").c_str());
    rmdir((root + "/sda").c_str());
    rmdir(root.c_str());
}
