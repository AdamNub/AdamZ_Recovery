#include "adamz/device/linux_sysfs_reader.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace adamz::device {
namespace {

constexpr std::size_t kMaxAttributeBytes = 64 * 1024;
constexpr std::size_t kMaxEntries = 4096;

core::Error IoError(const std::string& what) {
    return {core::ErrorCode::kIoFailure, what + ": " + std::strerror(errno),
            "linux-sysfs-reader", true, false};
}

core::Error InvalidSysfs(const std::string& what) {
    return {core::ErrorCode::kPreconditionFailed, what,
            "linux-sysfs-reader", false, false};
}

bool SafeEntryName(const char* name) {
    if (!name || !*name || std::strcmp(name, ".") == 0 ||
        std::strcmp(name, "..") == 0) return false;
    for (const unsigned char* p =
             reinterpret_cast<const unsigned char*>(name); *p; ++p) {
        if (!(std::isalnum(*p) || *p == '_' || *p == '-' || *p == '.')) return false;
    }
    return true;
}

using DirPtr = std::unique_ptr<DIR, decltype(&closedir)>;

core::Result<std::string> ReadAttribute(int directory_fd, const char* name) {
    const int fd = openat(directory_fd, name, O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0) return core::Result<std::string>::Failure(IoError(std::string("open ") + name));

    std::string value;
    char buffer[1024];
    while (true) {
        const ssize_t count = read(fd, buffer, sizeof(buffer));
        if (count < 0) {
            const int saved_errno = errno;
            close(fd);
            errno = saved_errno;
            return core::Result<std::string>::Failure(IoError(std::string("read ") + name));
        }
        if (count == 0) break;
        if (value.size() + static_cast<std::size_t>(count) > kMaxAttributeBytes) {
            close(fd);
            return core::Result<std::string>::Failure(
                InvalidSysfs(std::string("sysfs attribute too large: ") + name));
        }
        value.append(buffer, static_cast<std::size_t>(count));
    }
    close(fd);
    while (!value.empty() && (value.back() == '\n' || value.back() == '\r' ||
                               value.back() == ' ' || value.back() == '\t')) {
        value.pop_back();
    }
    return core::Result<std::string>::Success(std::move(value));
}

bool IsRealDirectoryAt(int directory_fd, const char* name, bool* exists) {
    struct stat info {};
    if (fstatat(directory_fd, name, &info, AT_SYMLINK_NOFOLLOW) != 0) {
        *exists = false;
        return false;
    }
    *exists = true;
    return S_ISDIR(info.st_mode);
}

bool HasAttribute(int directory_fd, const char* name) {
    struct stat info {};
    return fstatat(directory_fd, name, &info, 0) == 0 && S_ISREG(info.st_mode);
}

core::Result<std::uint64_t> ParseUnsigned(const std::string& value,
                                          const std::string& field) {
    if (value.empty()) {
        return core::Result<std::uint64_t>::Failure(
            InvalidSysfs("empty sysfs numeric attribute: " + field));
    }
    for (unsigned char ch : value) {
        if (ch < '0' || ch > '9') {
            return core::Result<std::uint64_t>::Failure(
                InvalidSysfs("invalid sysfs numeric attribute: " + field));
        }
    }
    errno = 0;
    char* end = nullptr;
    const unsigned long long parsed = std::strtoull(value.c_str(), &end, 10);
    if (errno == ERANGE || !end || *end != '\0') {
        return core::Result<std::uint64_t>::Failure(
            InvalidSysfs("overflow in sysfs numeric attribute: " + field));
    }
    return core::Result<std::uint64_t>::Success(
        static_cast<std::uint64_t>(parsed));
}

core::Result<std::string> ReadPartitionName(int directory_fd) {
    auto uevent = ReadAttribute(directory_fd, "uevent");
    if (!uevent.ok()) return core::Result<std::string>::Failure(uevent.error());
    std::string found;
    std::size_t start = 0;
    while (start <= uevent.value().size()) {
        const std::size_t end = uevent.value().find('\n', start);
        const std::string line = uevent.value().substr(
            start, end == std::string::npos ? std::string::npos : end - start);
        constexpr char prefix[] = "PARTNAME=";
        if (line.compare(0, sizeof(prefix) - 1, prefix) == 0) {
            if (!found.empty()) {
                return core::Result<std::string>::Failure(
                    InvalidSysfs("duplicate PARTNAME in sysfs uevent"));
            }
            found = line.substr(sizeof(prefix) - 1);
        }
        if (end == std::string::npos) break;
        start = end + 1;
    }
    return core::Result<std::string>::Success(std::move(found));
}

core::Result<bool> ReadOnlyFlag(int directory_fd) {
    auto value = ReadAttribute(directory_fd, "ro");
    if (!value.ok()) return core::Result<bool>::Failure(value.error());
    if (value.value() == "0") return core::Result<bool>::Success(false);
    if (value.value() == "1") return core::Result<bool>::Success(true);
    return core::Result<bool>::Failure(InvalidSysfs("invalid sysfs ro attribute"));
}

core::Result<LinuxSysfsPartition> ReadPartition(int directory_fd,
                                                const std::string& kernel_name) {
    auto name = ReadPartitionName(directory_fd);
    if (!name.ok()) return core::Result<LinuxSysfsPartition>::Failure(name.error());
    auto size_text = ReadAttribute(directory_fd, "size");
    if (!size_text.ok()) return core::Result<LinuxSysfsPartition>::Failure(size_text.error());
    auto sectors = ParseUnsigned(size_text.value(), "size");
    if (!sectors.ok()) return core::Result<LinuxSysfsPartition>::Failure(sectors.error());
    auto read_only = ReadOnlyFlag(directory_fd);
    if (!read_only.ok()) return core::Result<LinuxSysfsPartition>::Failure(read_only.error());

    LinuxSysfsPartition item;
    item.kernel_name = kernel_name;
    item.partition_name = name.value();
    item.size_512_byte_sectors = sectors.value();
    item.read_only = read_only.value();
    item.evidence_reference = "sysfs:block:" + kernel_name;
    return core::Result<LinuxSysfsPartition>::Success(std::move(item));
}

core::Result<bool> ScanPartitionDirectory(int directory_fd,
                                          const std::string& kernel_name,
                                          LinuxSysfsInventory& inventory) {
    if (!HasAttribute(directory_fd, "partition")) {
        return core::Result<bool>::Success(false);
    }
    auto partition = ReadPartition(directory_fd, kernel_name);
    if (!partition.ok()) return core::Result<bool>::Failure(partition.error());
    inventory.partitions.push_back(std::move(partition.value()));
    return core::Result<bool>::Success(true);
}

}  // namespace

core::Result<LinuxSysfsInventory>
PosixLinuxSysfsInventorySource::ReadPartitionInventory() {
    if (sys_block_root_.empty()) {
        return core::Result<LinuxSysfsInventory>::Failure(
            InvalidSysfs("sysfs block root is empty"));
    }
    const int root_fd = open(sys_block_root_.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
    if (root_fd < 0) {
        return core::Result<LinuxSysfsInventory>::Failure(IoError("open sysfs block root"));
    }
    const int root_copy = dup(root_fd);
    if (root_copy < 0) {
        const int saved_errno = errno;
        close(root_fd);
        errno = saved_errno;
        return core::Result<LinuxSysfsInventory>::Failure(IoError("duplicate sysfs root fd"));
    }
    DirPtr root_dir(fdopendir(root_copy), closedir);
    if (!root_dir) {
        const int saved_errno = errno;
        close(root_copy);
        close(root_fd);
        errno = saved_errno;
        return core::Result<LinuxSysfsInventory>::Failure(IoError("open sysfs directory stream"));
    }

    LinuxSysfsInventory inventory;
    inventory.snapshot_evidence_reference = "linux-sysfs:block-inventory";
    std::size_t visited = 0;
    int root_errno = 0;
    while (true) {
        errno = 0;
        dirent* disk_entry = readdir(root_dir.get());
        if (!disk_entry) {
            root_errno = errno;
            break;
        }
        if (!SafeEntryName(disk_entry->d_name)) continue;
        if (++visited > kMaxEntries) {
            close(root_fd);
            return core::Result<LinuxSysfsInventory>::Failure(
                InvalidSysfs("sysfs block entry limit exceeded"));
        }
        // adamz-audit-allow: SA-FS-002 reason=Linux /sys/block entries are kernel-owned symlinks; single child name validated by SafeEntryName()
        const int disk_fd = openat(root_fd, disk_entry->d_name,
                                   O_RDONLY | O_DIRECTORY | O_CLOEXEC);
        if (disk_fd < 0) {
            const int saved_errno = errno;
            close(root_fd);
            errno = saved_errno;
            return core::Result<LinuxSysfsInventory>::Failure(
                IoError("open sysfs block device entry"));
        }

        auto direct = ScanPartitionDirectory(disk_fd, disk_entry->d_name, inventory);
        if (!direct.ok()) {
            close(disk_fd);
            close(root_fd);
            return core::Result<LinuxSysfsInventory>::Failure(direct.error());
        }

        const int child_copy = dup(disk_fd);
        if (child_copy < 0) {
            const int saved_errno = errno;
            close(disk_fd);
            close(root_fd);
            errno = saved_errno;
            return core::Result<LinuxSysfsInventory>::Failure(IoError("duplicate disk fd"));
        }
        DirPtr children(fdopendir(child_copy), closedir);
        if (!children) {
            const int saved_errno = errno;
            close(child_copy);
            close(disk_fd);
            close(root_fd);
            errno = saved_errno;
            return core::Result<LinuxSysfsInventory>::Failure(IoError("read disk directory"));
        }
        int child_errno = 0;
        while (true) {
            errno = 0;
            dirent* child = readdir(children.get());
            if (!child) {
                child_errno = errno;
                break;
            }
            if (!SafeEntryName(child->d_name)) continue;
            if (++visited > kMaxEntries) {
                children.reset();
                close(disk_fd);
                close(root_fd);
                return core::Result<LinuxSysfsInventory>::Failure(
                    InvalidSysfs("sysfs block entry limit exceeded"));
            }
            bool child_exists = false;
            const bool child_is_directory =
                IsRealDirectoryAt(disk_fd, child->d_name, &child_exists);
            if (!child_exists) {
                const int saved_errno = errno;
                children.reset();
                close(disk_fd);
                close(root_fd);
                errno = saved_errno;
                return core::Result<LinuxSysfsInventory>::Failure(
                    IoError("inspect sysfs partition entry"));
            }
            if (!child_is_directory) continue;  // Do not follow holders/slaves symlinks.
            const int child_fd = openat(disk_fd, child->d_name,
                                        O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
            if (child_fd < 0) {
                const int saved_errno = errno;
                children.reset();
                close(disk_fd);
                close(root_fd);
                errno = saved_errno;
                return core::Result<LinuxSysfsInventory>::Failure(
                    IoError("open sysfs partition entry"));
            }
            const std::string kernel_name = std::string(disk_entry->d_name) +
                                            "/" + child->d_name;
            auto scanned = ScanPartitionDirectory(child_fd, kernel_name, inventory);
            close(child_fd);
            if (!scanned.ok()) {
                children.reset();
                close(disk_fd);
                close(root_fd);
                return core::Result<LinuxSysfsInventory>::Failure(scanned.error());
            }
        }
        children.reset();
        close(disk_fd);
        if (child_errno != 0) {
            close(root_fd);
            errno = child_errno;
            return core::Result<LinuxSysfsInventory>::Failure(IoError("enumerate disk partitions"));
        }
    }
    root_dir.reset();
    close(root_fd);
    if (root_errno != 0) {
        errno = root_errno;
        return core::Result<LinuxSysfsInventory>::Failure(IoError("enumerate sysfs block devices"));
    }
    return core::Result<LinuxSysfsInventory>::Success(std::move(inventory));
}

}  // namespace adamz::device
