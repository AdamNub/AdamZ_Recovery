#include <cassert>
#include <fstream>
#include <string>
#include <sys/stat.h>
#include <unistd.h>

#include "adamz/device/linux_sysfs_reader.h"

namespace {

void MakeDirectory(const std::string& path) {
    assert(mkdir(path.c_str(), 0700) == 0);
}

void WriteFile(const std::string& path, const std::string& value) {
    std::ofstream output(path);
    assert(output.good());
    output << value;
    output.close();
    assert(output.good());
}

void RemoveFixture(const std::string& root) {
    const std::string part = root + "/mmcblk0/mmcblk0p1";
    const std::string disk = root + "/mmcblk0";
    unlink((part + "/partition").c_str());
    unlink((part + "/size").c_str());
    unlink((part + "/ro").c_str());
    unlink((part + "/uevent").c_str());
    rmdir(part.c_str());
    rmdir(disk.c_str());
    rmdir(root.c_str());
}

}  // namespace

int main() {
    char template_path[] = "/tmp/adamz-sysfs-fixture-XXXXXX";
    char* created = mkdtemp(template_path);
    assert(created != nullptr);
    const std::string root(created);
    const std::string disk = root + "/mmcblk0";
    const std::string part = disk + "/mmcblk0p1";
    MakeDirectory(disk);
    MakeDirectory(part);

    WriteFile(part + "/partition", "1\n");
    WriteFile(part + "/size", "4096\n");
    WriteFile(part + "/ro", "1\n");
    WriteFile(part + "/uevent",
              "MAJOR=179\nMINOR=1\nDEVNAME=mmcblk0p1\nPARTNAME=boot_a\n");

    adamz::device::PosixLinuxSysfsInventorySource source(root);
    auto result = source.ReadPartitionInventory();
    assert(result.ok());
    assert(result.value().partitions.size() == 1);
    const auto& found = result.value().partitions.front();
    assert(found.kernel_name == "mmcblk0/mmcblk0p1");
    assert(found.partition_name == "boot_a");
    assert(found.size_512_byte_sectors == 4096);
    assert(found.read_only);
    assert(found.evidence_reference == "sysfs:block:mmcblk0/mmcblk0p1");

    WriteFile(part + "/ro", "2\n");
    assert(!source.ReadPartitionInventory().ok());
    WriteFile(part + "/ro", "0\n");
    WriteFile(part + "/size", "184467440737095516160\n");
    assert(!source.ReadPartitionInventory().ok());

    RemoveFixture(root);
    return 0;
}
