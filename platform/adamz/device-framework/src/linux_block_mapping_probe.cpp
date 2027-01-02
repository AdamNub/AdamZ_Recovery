#include "adamz/device/linux_block_mapping_probe.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstring>
#include <set>
#include <string>
#include <utility>

#include <sys/stat.h>
#include <sys/sysmacros.h>

namespace adamz::device {

core::Result<BlockDeviceNodeIdentity>
PosixBlockDeviceNodeInspector::Inspect(const std::string& canonical_node_path) {
    if (canonical_node_path.empty() || canonical_node_path.size() > 512) {
        return core::Result<BlockDeviceNodeIdentity>::Failure(
            {core::ErrorCode::kInvalidArgument,
             "Block-device node path is empty or oversized",
             "block-device-node-inspector", false, false});
    }
    struct stat info {};
    if (stat(canonical_node_path.c_str(), &info) != 0) {
        return core::Result<BlockDeviceNodeIdentity>::Failure(
            {core::ErrorCode::kIoFailure,
             "Cannot stat resolved block-device node",
             "block-device-node-inspector", true, false});
    }
    if (!S_ISBLK(info.st_mode)) {
        return core::Result<BlockDeviceNodeIdentity>::Success(
            {false, 0, 0});
    }
    return core::Result<BlockDeviceNodeIdentity>::Success({
        true,
        static_cast<std::uint32_t>(major(info.st_rdev)),
        static_cast<std::uint32_t>(minor(info.st_rdev))});
}

namespace {

core::Error Err(core::ErrorCode code, const std::string& message) {
    return {code, message, "linux-block-mapping-probe", false, false};
}

bool Safe(const std::string& value) {
    if (value.empty() || value.size() > 128 || value == "." ||
        value == ".." || value.find('/') != std::string::npos) {
        return false;
    }
    for (unsigned char c : value) {
        if (!(std::isalnum(c) || c == '_' || c == '-' || c == '.')) {
            return false;
        }
    }
    return true;
}

bool Decimal(const std::string& value, std::uint64_t& parsed) {
    if (value.empty() ||
        value.find_first_not_of("0123456789") != std::string::npos) {
        return false;
    }
    try {
        std::size_t consumed = 0;
        const auto number = std::stoull(value, &consumed, 10);
        if (consumed != value.size()) return false;
        parsed = number;
        return true;
    } catch (...) {
        return false;
    }
}

core::Result<std::string> Read(int directory, const char* name) {
    const int fd = openat(directory, name, O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0) {
        return core::Result<std::string>::Failure(
            Err(core::ErrorCode::kIoFailure, std::string("open sysfs ") + name));
    }

    std::string value;
    char buffer[256];
    for (;;) {
        const ssize_t count = read(fd, buffer, sizeof(buffer));
        if (count < 0) {
            close(fd);
            return core::Result<std::string>::Failure(
                Err(core::ErrorCode::kIoFailure, std::string("read sysfs ") + name));
        }
        if (count == 0) break;
        if (value.size() + static_cast<std::size_t>(count) > 4096) {
            close(fd);
            return core::Result<std::string>::Failure(
                Err(core::ErrorCode::kInvalidArgument, "sysfs attribute too large"));
        }
        value.append(buffer, static_cast<std::size_t>(count));
    }
    close(fd);

    while (!value.empty() &&
           (value.back() == '\n' || value.back() == '\r' || value.back() == ' ')) {
        value.pop_back();
    }
    return core::Result<std::string>::Success(std::move(value));
}

bool Pair(const std::string& value, std::uint32_t& major,
          std::uint32_t& minor) {
    const auto separator = value.find(':');
    if (separator == std::string::npos ||
        value.find(':', separator + 1) != std::string::npos) {
        return false;
    }

    std::uint64_t parsed_major = 0;
    std::uint64_t parsed_minor = 0;
    if (!Decimal(value.substr(0, separator), parsed_major) ||
        !Decimal(value.substr(separator + 1), parsed_minor) ||
        parsed_major > UINT32_MAX || parsed_minor > UINT32_MAX ||
        (parsed_major == 0 && parsed_minor == 0)) {
        return false;
    }

    major = static_cast<std::uint32_t>(parsed_major);
    minor = static_cast<std::uint32_t>(parsed_minor);
    return true;
}

bool Size(const std::string& value, std::uint64_t& bytes) {
    std::uint64_t sectors = 0;
    if (!Decimal(value, sectors) || sectors == 0 ||
        sectors > UINT64_MAX / 512) {
        return false;
    }
    bytes = sectors * 512;
    return true;
}

core::Result<std::string> Key(int directory, const std::string& key) {
    auto uevent = Read(directory, "uevent");
    if (!uevent.ok()) {
        return core::Result<std::string>::Failure(uevent.error());
    }

    const std::string prefix = key + "=";
    std::string found;
    std::size_t position = 0;
    while (position <= uevent.value().size()) {
        const auto end = uevent.value().find('\n', position);
        const auto line = uevent.value().substr(
            position, end == std::string::npos ? std::string::npos : end - position);
        if (line.compare(0, prefix.size(), prefix) == 0) {
            if (!found.empty()) {
                return core::Result<std::string>::Failure(
                    Err(core::ErrorCode::kInvalidArgument, "duplicate uevent field"));
            }
            found = line.substr(prefix.size());
        }
        if (end == std::string::npos) break;
        position = end + 1;
    }
    return core::Result<std::string>::Success(std::move(found));
}

core::Result<bool> Add(
    int directory, std::vector<PosixLinuxBlockMappingProbe::Record>& output) {
    auto dev = Read(directory, "dev");
    auto size = Read(directory, "size");
    auto device_name = Key(directory, "DEVNAME");
    auto partition_name = Key(directory, "PARTNAME");
    if (!dev.ok()) return core::Result<bool>::Failure(dev.error());
    if (!size.ok()) return core::Result<bool>::Failure(size.error());
    if (!device_name.ok()) return core::Result<bool>::Failure(device_name.error());
    if (!partition_name.ok()) {
        return core::Result<bool>::Failure(partition_name.error());
    }

    std::uint32_t major = 0;
    std::uint32_t minor = 0;
    std::uint64_t bytes = 0;
    if (!Pair(dev.value(), major, minor) ||
        !Size(size.value(), bytes) || !Safe(device_name.value())) {
        return core::Result<bool>::Failure(
            Err(core::ErrorCode::kInvalidArgument, "invalid dev, size or DEVNAME"));
    }

    std::string logical_name = partition_name.value();
    if (logical_name.empty()) {
        const int dm = openat(directory, "dm",
                              O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
        if (dm >= 0) {
            auto name = Read(dm, "name");
            close(dm);
            if (!name.ok()) return core::Result<bool>::Failure(name.error());
            logical_name = name.value();
        } else if (errno != ENOENT) {
            return core::Result<bool>::Failure(
                Err(core::ErrorCode::kIoFailure, "cannot inspect device-mapper metadata"));
        }
    }

    if (logical_name.empty()) return core::Result<bool>::Success(false);
    if (!Safe(logical_name)) {
        return core::Result<bool>::Failure(
            Err(core::ErrorCode::kInvalidArgument, "unsafe logical block name"));
    }

    output.push_back({logical_name, device_name.value(), major, minor, bytes});
    return core::Result<bool>::Success(true);
}

bool IsPartitionDirectory(int directory) {
    struct stat status {};
    return fstatat(directory, "partition", &status, AT_SYMLINK_NOFOLLOW) == 0 &&
           S_ISREG(status.st_mode);
}

}  // namespace

core::Result<std::vector<PosixLinuxBlockMappingProbe::Record>>
PosixLinuxBlockMappingProbe::Scan() const {
    const int root = open(root_.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
    if (root < 0) {
        return core::Result<std::vector<Record>>::Failure(
            Err(core::ErrorCode::kIoFailure, "cannot open sysfs block root"));
    }

    const int root_copy = dup(root);
    DIR* directory = root_copy < 0 ? nullptr : fdopendir(root_copy);
    if (!directory) {
        if (root_copy >= 0) close(root_copy);
        close(root);
        return core::Result<std::vector<Record>>::Failure(
            Err(core::ErrorCode::kIoFailure, "cannot enumerate sysfs block root"));
    }

    std::vector<Record> output;
    std::size_t count = 0;
    int enumeration_error = 0;

    while (true) {
        errno = 0;
        dirent* entry = readdir(directory);
        if (!entry) {
            enumeration_error = errno;
            break;
        }

        const std::string name = entry->d_name;
        if (!Safe(name)) continue;
        if (++count > 4096) {
            closedir(directory);
            close(root);
            return core::Result<std::vector<Record>>::Failure(
                Err(core::ErrorCode::kInvalidArgument, "sysfs entry limit exceeded"));
        }

        // /sys/block entries are kernel-owned links to block-device directories.
        // adamz-audit-allow: SA-FS-002 reason=Linux /sys/block entries are kernel-owned symlinks; single child name validated by Safe()
        const int device = openat(root, name.c_str(),
                                  O_RDONLY | O_DIRECTORY | O_CLOEXEC);
        if (device < 0) {
            closedir(directory);
            close(root);
            return core::Result<std::vector<Record>>::Failure(
                Err(core::ErrorCode::kIoFailure, "cannot open sysfs block entry"));
        }

        auto added = Add(device, output);
        if (!added.ok()) {
            close(device);
            closedir(directory);
            close(root);
            return core::Result<std::vector<Record>>::Failure(added.error());
        }

        const int child_copy = dup(device);
        DIR* children = child_copy < 0 ? nullptr : fdopendir(child_copy);
        if (!children) {
            if (child_copy >= 0) close(child_copy);
            close(device);
            closedir(directory);
            close(root);
            return core::Result<std::vector<Record>>::Failure(
                Err(core::ErrorCode::kIoFailure, "cannot enumerate sysfs partitions"));
        }

        while (true) {
            errno = 0;
            dirent* child = readdir(children);
            if (!child) {
                if (errno) enumeration_error = errno;
                break;
            }

            const std::string child_name = child->d_name;
            if (!Safe(child_name)) continue;
            if (++count > 4096) {
                closedir(children);
                close(device);
                closedir(directory);
                close(root);
                return core::Result<std::vector<Record>>::Failure(
                    Err(core::ErrorCode::kInvalidArgument, "sysfs entry limit exceeded"));
            }

            // Partition entries are kernel-owned symlinks on common Linux layouts.
            // Follow only a validated single child name, then require its partition
            // attribute; holders/slaves/power/queue and other helper directories skip.
            struct stat child_status {};
            if (fstatat(device, child_name.c_str(), &child_status, 0) != 0) {
                enumeration_error = errno;
                break;
            }
            if (!S_ISDIR(child_status.st_mode)) continue;

            // adamz-audit-allow: SA-FS-002 reason=Linux sysfs partition entries are kernel-owned symlinks; single child name validated by Safe()
            const int partition = openat(device, child_name.c_str(),
                                         O_RDONLY | O_DIRECTORY | O_CLOEXEC);
            if (partition < 0) {
                enumeration_error = errno;
                break;
            }
            if (IsPartitionDirectory(partition)) {
                auto partition_added = Add(partition, output);
                if (!partition_added.ok()) {
                    close(partition);
                    closedir(children);
                    close(device);
                    closedir(directory);
                    close(root);
                    return core::Result<std::vector<Record>>::Failure(
                        partition_added.error());
                }
            }
            close(partition);
        }

        closedir(children);
        close(device);
        if (enumeration_error) {
            closedir(directory);
            close(root);
            return core::Result<std::vector<Record>>::Failure(
                Err(core::ErrorCode::kIoFailure, "sysfs enumeration failed"));
        }
    }

    closedir(directory);
    close(root);
    if (enumeration_error) {
        return core::Result<std::vector<Record>>::Failure(
            Err(core::ErrorCode::kIoFailure, "sysfs enumeration failed"));
    }
    return core::Result<std::vector<Record>>::Success(std::move(output));
}

core::Result<std::vector<PartitionMappingEvidence>>
PosixLinuxBlockMappingProbe::ReadMappings(const PartitionCatalogSnapshot& catalog) {
    if (!catalog.identity.verified || catalog.identity.hardware_id.empty() ||
        !catalog.generation) {
        return core::Result<std::vector<PartitionMappingEvidence>>::Failure(
            Err(core::ErrorCode::kPreconditionFailed, "verified catalog required"));
    }

    auto scan = Scan();
    if (!scan.ok()) {
        return core::Result<std::vector<PartitionMappingEvidence>>::Failure(scan.error());
    }

    std::vector<PartitionMappingEvidence> output;
    std::set<std::string> names;
    for (const auto& record : scan.value()) {
        const auto partition = std::find_if(
            catalog.partitions.begin(), catalog.partitions.end(),
            [&](const auto& item) { return item.logical_name == record.logical; });
        if (partition == catalog.partitions.end()) continue;

        if (partition->size_bytes != record.bytes ||
            !names.insert(record.logical).second) {
            return core::Result<std::vector<PartitionMappingEvidence>>::Failure(
                Err(core::ErrorCode::kPreconditionFailed,
                    "live sysfs name is ambiguous or size mismatches catalog"));
        }

        const std::string reference =
            "linuxblk:" + std::to_string(catalog.generation) + ":" +
            std::to_string(record.major) + ":" + std::to_string(record.minor);
        output.push_back({record.logical, catalog.identity.hardware_id, reference,
                          record.bytes, catalog.generation,
                          "sysfs:" + std::to_string(record.major) + ":" +
                              std::to_string(record.minor)});
    }

    if (output.empty()) {
        return core::Result<std::vector<PartitionMappingEvidence>>::Failure(
            Err(core::ErrorCode::kPreconditionFailed,
                "no catalog partitions matched live sysfs"));
    }

    {
        std::lock_guard<std::mutex> lock(mutex_);
        last_ = std::move(scan.value());
        generation_ = catalog.generation;
    }
    return core::Result<std::vector<PartitionMappingEvidence>>::Success(std::move(output));
}

core::Result<VerifiedBlockDeviceTarget>
PosixLinuxBlockMappingProbe::ResolveVerifiedMapping(
    const VerifiedPartitionMapping& mapping) {
    std::vector<Record> previous;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (generation_ != mapping.catalog_generation) {
            return core::Result<VerifiedBlockDeviceTarget>::Failure(
                Err(core::ErrorCode::kPreconditionFailed, "mapping generation expired"));
        }
        previous = last_;
    }

    auto current = Scan();
    if (!current.ok()) {
        return core::Result<VerifiedBlockDeviceTarget>::Failure(current.error());
    }

    const auto before = std::find_if(
        previous.begin(), previous.end(),
        [&](const auto& item) { return item.logical == mapping.logical_name; });
    const auto after = std::find_if(
        current.value().begin(), current.value().end(),
        [&](const auto& item) { return item.logical == mapping.logical_name; });

    if (before == previous.end() || after == current.value().end() ||
        before->major != after->major || before->minor != after->minor ||
        before->node != after->node || before->bytes != after->bytes ||
        after->bytes != mapping.size_bytes) {
        return core::Result<VerifiedBlockDeviceTarget>::Failure(
            Err(core::ErrorCode::kPreconditionFailed, "live block mapping changed"));
    }

    const std::string reference =
        "linuxblk:" + std::to_string(mapping.catalog_generation) + ":" +
        std::to_string(after->major) + ":" + std::to_string(after->minor);
    if (reference != mapping.opaque_target_reference) {
        return core::Result<VerifiedBlockDeviceTarget>::Failure(
            Err(core::ErrorCode::kPreconditionFailed, "opaque reference mismatch"));
    }

    if (device_node_root_.empty() || device_node_root_.size() > 384) {
        return core::Result<VerifiedBlockDeviceTarget>::Failure(
            Err(core::ErrorCode::kPreconditionFailed,
                "configured block-device node root is invalid"));
    }
    const std::string node_path =
        device_node_root_ + "/" + after->node;
    PosixBlockDeviceNodeInspector posix_inspector;
    IBlockDeviceNodeInspector& inspector =
        node_inspector_ ? *node_inspector_ : posix_inspector;
    auto node = inspector.Inspect(node_path);
    if (!node.ok()) {
        return core::Result<VerifiedBlockDeviceTarget>::Failure(node.error());
    }
    if (!node.value().is_block_device ||
        node.value().major != after->major ||
        node.value().minor != after->minor) {
        return core::Result<VerifiedBlockDeviceTarget>::Failure(
            Err(core::ErrorCode::kPreconditionFailed,
                "resolved /dev/block node is not the matching block device"));
    }

    return core::Result<VerifiedBlockDeviceTarget>::Success(
        {node_path, after->major, after->minor, after->bytes});
}

}  // namespace adamz::device
