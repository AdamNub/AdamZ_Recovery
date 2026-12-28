#include <algorithm>
#include <cassert>
#include <fstream>
#include <string>
#include <sys/stat.h>
#include <unistd.h>

#include "adamz/device/linux_block_mapping_probe.h"

namespace {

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

    adamz::device::PosixLinuxBlockMappingProbe probe(root);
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
            assert(target.value().canonical_device_node == "/dev/block/dm-0");
            assert(target.value().expected_major == 253);
            assert(target.value().expected_minor == 0);
        } else if (mapping.logical_name == "vendor_a") {
            found_partition = true;
            assert(target.value().canonical_device_node == "/dev/block/sda1");
            assert(target.value().expected_major == 8);
            assert(target.value().expected_minor == 1);
        }
    }
    assert(found_dm && found_partition);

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
